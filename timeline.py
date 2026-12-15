"""UTF-8 timeline manifest. Keep segment indices stable on failures."""
from dataclasses import dataclass
import json, math, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
import configparser

def tools():
    cfg = configparser.ConfigParser(interpolation=None)
    cfg.read(HERE / 'KillLogFinder.ini', encoding='utf-16')
    return cfg['KillLogFinder']

# Coarse stroke counts in 5 x 4 cells. No frame, text bitmap or player data.
DENSITY = [0, 8, 1, 4, 0, 6, 2, 2, 0, 4, 0, 6, 1, 15, 5, 15, 5, 12, 9, 8, 0, 12, 8, 12, 0, 16, 5, 11, 7, 16, 13, 8, 3, 8, 10, 12, 0, 12, 6, 9, 7, 10, 7, 7, 10, 5, 10, 4]
WHITE = bytes(int(x>160) for x in range(256))
DARK = bytes(int(x<100) for x in range(256))

def rows(frame):
    for slot in range(4):
        top = 140-33*slot
        band = b''.join(frame[y*960+390:y*960+590] for y in range(top-4,top+20))
        if band.translate(DARK).count(1)<3000:continue
        bits = band.translate(WHITE)
        if bits.count(1)<235:continue
        lines = [int.from_bytes(bits[k:k+200],'little') for k in range(0,len(bits),200)]
        cost = 115
        row = None
        for j in range(1,8):
            for x in range(79,139):
                # The punctuation has a tall narrow stroke above a separate dot.
                if sum(bits[(j+h)*200+x+58] for h in range(3,11))<6:continue
                if bits[(j+1)*200+x+58] or not bits[(j+13)*200+x+58]:continue
                diff=0
                for y in range(4):
                    base=(j+y*4)*200+x
                    for col in range(12):
                        a=base+col*5
                        total=sum(bits.count(1,k,k+5) for k in range(a,a+800,200))
                        diff+=abs(total-DENSITY[12*y+col])
                    if diff>=cost:break
                if diff<cost:
                    name=tuple((line&((1<<(x*8))-1))<<((140-x)*8) for line in lines[j:j+16])
                    if sum(v.bit_count() for v in name)<24:continue
                    cost=diff
                    row=(slot,x,name,diff)
        if row:yield row

@dataclass
class Track:
    first: int
    last: int
    name: tuple
    slot: int
    confirmed: bool = False

def similarity(a,b):
    # Compare glyphs relative to the suffix. Never use OCR spelling as identity.
    size=sum(x.bit_count() for x in a+b)
    if not size:return 0
    return max(2*sum(((x<<(8*dx))&y).bit_count() for x,y in zip(u,v))/size
               for u,v in [(a,b),(b,a)] for dx in range(3))

class Tracker:
    def __init__(self):
        self.active=[]

    def step(self,i,found):
        # At 5 Hz tolerate three missed samples on a confirmed row.
        self.active=[t for t in self.active if i-t.last<=(4 if t.confirmed else 2)]
        # Identical rows can coexist for a sample during a slide. Keep similar
        # but distinct names separate and match rows one-to-one across slots.
        unique=[]
        for slot,name in found:
            if not any(similarity(name,other)>.975 for _,other in unique):
                unique.append((slot,name))
        found=unique
        pairs=[]
        for j,(slot,name) in enumerate(found):
            for k,t in enumerate(self.active):
                score=similarity(name,t.name)
                if score>=.76:
                    pairs.append((score,slot==t.slot,t.last,j,k))
        used=set()
        matched=set()
        hits=[]
        for _,_,_,j,k in sorted(pairs,reverse=True):
            if j in matched or k in used:continue
            used.add(k)
            matched.add(j)
            t=self.active[k]
            if not t.confirmed:
                hits.append(t.first)
                t.confirmed=True
            t.last=i
            t.slot=found[j][0]
        for j,(slot,name) in enumerate(found):
            if j not in matched:self.active.append(Track(i,i,name,slot))
        return hits

COMMON = ['-v', 'error', '-protocol_whitelist', 'file',
          '-format_whitelist', 'avi,mov,matroska,webm,mov,mp4,m4a,3gp,3g2,mj2,mpegts,mpeg,flv,asf']
KW = dict(creationflags=subprocess.CREATE_NO_WINDOW, stdin=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

def probe_video(path):
    info = json.loads(subprocess.check_output(
        [tools()['ffprobe'], *COMMON, '-select_streams', 'v',
         '-show_entries', 'stream=start_time,width,height,duration:format=start_time,duration',
         '-of', 'json', path], timeout=30, **KW))
    if len(info['streams']) != 1:
        return None
    v = info['streams'][0]
    if abs(float(v.get('start_time', 0))) > .001 or abs(float(info['format'].get('start_time', 0))) > .001:
        return None
    if v['width'] < 240 or not 1.2 <= v['width'] / v['height'] <= 2.2:
        return None
    dur = float(v.get('duration', info['format'].get('duration', 0)))
    if not math.isfinite(dur) or dur <= 0:
        return None
    return dur

def run_one_segment(path, start, duration, emit_fn, tracker=None):
    args = [tools()['ffmpeg'], *COMMON, '-nostdin', '-threads', '2', '-ss', str(start), '-i', path,
            '-an', '-sn', '-dn', '-map', '0:v:0', '-frames:v', str(max(1,math.ceil(duration*5-1e-6))),
            '-filter_threads', '2', '-vf', f'trim=duration={duration:.9f},fps=5:start_time=0:round=up:eof_action=pass,crop=iw:ih/3:0:ih-oh,scale=960:180,format=gray',
            '-threads', '1', '-f', 'rawvideo', 'pipe:1']
    with subprocess.Popen(args, stdout=subprocess.PIPE, **KW) as decoder:
        try:
            tracker=tracker or Tracker()
            count=0
            pending={}
            while True:
                frame=decoder.stdout.read(960*180)
                if not frame:break
                if len(frame)!=960*180:return 22,0
                found=[(slot,name) for slot,_,name,_ in rows(frame)]
                for onset in tracker.step(count,found):
                    pending[onset]=pending.get(onset,0)+1
                # Wait for confirmation without changing the timestamp or output ordering.
                index=count-2
                if index>=0 and (index in pending or index%10==0):
                    emit_fn(index,pending.pop(index,0))
                count+=1
            for index in sorted(pending):emit_fn(index,pending[index])
            if decoder.wait() or not count or count < math.floor(duration * 5) - 2:
                return 22, 0
            emit_fn(count - 1, 0)
            # Carry only confirmed notices into a physically adjacent placement.
            tracker.active=[Track(-1,t.last-count,t.name,t.slot,True)
                            for t in tracker.active if t.confirmed and count-t.last<=4]
            return 0, count
        finally:
            if decoder.poll() is None:
                decoder.kill()


def timeline(manifest,out):
    jobs=[]
    for line in manifest.read_text(encoding='utf-8').split('\n'):
        if not line:continue
        a,b,name,*placement=line.split('\t')
        if len(placement) not in (0,3):return 21
        layer,first,last=map(int,placement) if placement else (None,None,None)
        jobs.append((float(a),float(b),Path(name),layer,first,last))
    if not jobs or len(jobs)>10000:return 21
    durations={}
    edges={}
    with out.open('x',encoding='ascii') as f:
        for i,(start,dur,path,layer,first,last) in enumerate(jobs):
            def emit(n,h):
                f.write(f'{i} {n} {h}\n'); f.flush()
            try:
                if path not in durations:durations[path]=probe_video(path)
                end=durations[path]
                if dur==0 and len(jobs)==1:dur=end
                if not end or not 0<=start<end or not 0<dur<=14400 or start+dur>end+.05:
                    emit(0,-1);continue
                tracker=Tracker()
                previous=edges.pop(layer,None)
                if previous and previous[0]==path and previous[1]+1==first:
                    gap=start-previous[2]
                    if -.0011<=gap<=.6:
                        tracker=previous[3]
                        for track in tracker.active:
                            track.last-=round(max(0,gap)*5)
                code,_=run_one_segment(path,start,min(dur,end-start),emit,tracker)
                if not code and layer is not None:
                    edges[layer]=(path,last,start+dur,tracker)
                if code==12:return 12
                if code:emit(0,-1)
            except (OSError,ValueError,subprocess.SubprocessError,TypeError):
                emit(0,-1)
    return 0
if __name__=='__main__':
    try:sys.exit(timeline(Path(sys.argv[1]),Path(sys.argv[2])))
    except Exception:sys.exit(23)
