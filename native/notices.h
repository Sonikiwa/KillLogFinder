#pragma once
namespace notices {
using std::to_wstring;
static HWND combo,browse,query_box,list,search,jump,refresh,note;

static bool visible=true;
static bool multi_only=false;

struct Segment {
    source::File file;
    int layer=0;
    int clip_start=0,clip_end=0;
    int seg_first=0,seg_last=0;
    int64_t object=0;
    long long clip_ms=0;
    double src_start=0.0,src_dur=0.0;
    bool operator==(const Segment& b)const{
        return object==b.object&&file==b.file&&layer==b.layer&&clip_start==b.clip_start&&clip_end==b.clip_end&&
               seg_first==b.seg_first&&seg_last==b.seg_last&&clip_ms==b.clip_ms&&src_dur==b.src_dur;
    }
};
struct Entry {
    source::File file;
    bool jumpable=false;
    bool manual_file=false,all=false;
    std::wstring caution;
    std::vector<Segment> segments;
    int clip_count=0;
};
struct TimelineScan {
    EDIT_INFO info{};
    int range_first=0,range_last=0;
    bool has_range=false;
    int scene=-1,rate=0,scale=0;
    double seconds=0.0;
    std::vector<Entry> entries;
    bool failed=false; int skipped=0; std::wstring reason;
};
struct RawHit { int sid,n,h; double src_t; int key=-1; };
struct Anchor {
    int sid,count;
    double source_time;
    int64_t owner;
    int first,last,frame;
};
static std::atomic<uint64_t> project{0};
static uint64_t scan_project=0;
static std::vector<Anchor> anchors;
static std::vector<Segment> original;
static int selection=-1;
struct HitRow {
    int key=-1;
    int frame=-1;
    int layer=0;
    bool jumpable=false;
    std::wstring label;
};

static TimelineScan tscan;
static Entry chosen{};
static uint64_t version=0;
static int range_first=0,range_last=0;
static bool range_explicit=false;
static double seconds_per_frame=0.0;
static std::vector<HitRow> rows;
static HANDLE group=nullptr,process=nullptr;
static fs::path output,manifest;
static std::wstring warnings;

static void say(const std::wstring& msg){SetWindowTextW(note,msg.c_str());}
static void reset(){
    KillTimer(panel,3);anchors.clear();original.clear();selection=-1;
    rows.clear();SendMessageW(list,LB_RESETCONTENT,0,0);EnableWindow(jump,FALSE);
}
static void stop(){
    KillTimer(panel,2);
    if(!manifest.empty()){DeleteFileW(manifest.c_str());manifest.clear();}
    if(group)CloseHandle(group);
    if(process)CloseHandle(process);
    group=process=nullptr;
    if(!output.empty()){DeleteFileW(output.c_str());output.clear();}
    if(search){
        EnableWindow(combo,TRUE);EnableWindow(refresh,TRUE);
        if(browse)EnableWindow(browse,TRUE);
        if(query_box)EnableWindow(query_box,TRUE);
        SetWindowTextW(search,L"通知を検索");
    }
}
static std::wstring stamp(double s){
    if(s<0)s=0;
    auto n=llround(s*1000);
    wchar_t buf[64];swprintf_s(buf,L"%02lld:%02lld:%02lld.%03lld",n/3600000,n/60000%60,n/1000%60,n%1000);return buf;
}
static bool parse_double_strict(const std::string& s,double& out){
    if(s.empty())return false;
    auto res=std::from_chars(s.data(),s.data()+s.size(),out);
    return res.ec==std::errc{}&&res.ptr==s.data()+s.size()&&std::isfinite(out);
}
static bool parse_query(const std::wstring& raw, bool& out_multi, std::wstring& err){
    std::wstring q;
    for(wchar_t c:raw)if(!iswspace(c)&&c!=L'　')q.push_back(c);
    out_multi=false;
    if(q.empty()){err=L"探す場面を入力してください（例：敵を倒したシーン／連続キル）。";return false;}
    for(auto w:{L"ない",L"なく",L"ずに",L"以外",L"できな",L"でも",L"または",L"じゃな",L"しない",L"されない",L"抜き",L"除",L"したい",L"倒したい",L"たおしたい"}){
        if(q.find(w)!=std::wstring::npos){err=L"否定・願望・複合条件は未対応です。「敵を倒したシーン」「連続キル」のように指定してください。";return false;}
    }
    for(auto w:{L"やられ",L"倒され",L"たおされ",L"デス",L"死ん",L"キルされ",L"落ちた"}){
        if(q.find(w)!=std::wstring::npos){err=L"被撃破は実機表示の検証が未完了のため未対応です。現在は自分の撃破通知のみ対応しています。";return false;}
    }
    for(auto w:{L"味方",L"仲間",L"アシスト",L"敵が"}){
        if(q.find(w)!=std::wstring::npos){err=L"味方の撃破やアシストは実機通知での確実な区別が未検証のため未対応です。";return false;}
    }
    bool kill_intent=false;
    for(auto w:{L"倒し",L"たおし",L"キル",L"撃破",L"倒す",L"たおす"}){
        if(q.find(w)!=std::wstring::npos){kill_intent=true;break;}
    }
    if(!kill_intent){err=L"現在は画面下の自分の撃破通知のみ対応しています（例：敵を倒したシーン／連続キル）。";return false;}
    for(auto w:{L"連続",L"連キル",L"連撃",L"2連",L"3連",L"4連",L"複数",L"同時",L"まとめ"}){
        if(q.find(w)!=std::wstring::npos){out_multi=true;break;}
    }
    return true;
}

static void collect_videos(void* data,EDIT_SECTION* edit){
    auto& s=*static_cast<TimelineScan*>(data);
    try{
        auto& info=s.info;
        s.scene=info.scene_id;s.rate=info.rate;s.scale=info.scale;
        if(s.rate<=0||s.scale<=0||info.layer_max>1000){s.failed=true;return;}
        s.seconds=double(s.scale)/s.rate;
        const int stop=std::min(s.range_last,info.frame_max);
        if(stop<s.range_first)return;
        int count=0;
        for(int layer=0;layer<=info.layer_max;++layer){
            for(int f=s.range_first;f<=stop;){
                auto o=edit->find_object(layer,f);
                if(!o)break;
                auto p=edit->get_object_layer_frame(o);
                if(p.start>stop)break;
                if(++count>10000||p.end<f||p.end==INT_MAX){s.failed=true;s.entries.clear();return;}
                f=p.end+1;
                int n=edit->count_object_effect(o,L"動画ファイル");
                if(!n)continue;
                auto item=[&](LPCWSTR key){auto v=edit->get_object_item_value(o,L"動画ファイル",key);return std::string(v?v:"");};
                source::File file;
                auto raw_path=item(L"ファイル");
                if(raw_path.empty()||!file.load(fs::u8path(raw_path).lexically_normal())){++s.skipped;s.reason=L"素材が参照不可";continue;}

                // Evaluate whether timeline <-> source mapping is strictly certain
                bool clip_jumpable=true;
                std::wstring reason;
                if(n!=1){clip_jumpable=false;reason=L"動画効果が複数";}
                else if(edit->get_object_section_num(o)!=1){clip_jumpable=false;reason=L"中間点あり";}
                double speed=0.0;
                auto speed_s=item(L"再生速度");
                if(clip_jumpable&&(!parse_double_strict(speed_s,speed)||std::abs(speed-100.0)>1e-4)){
                    clip_jumpable=false;reason=L"変速あり";
                }
                if(clip_jumpable&&item(L"ループ再生")!="0"){
                    clip_jumpable=false;reason=L"ループ再生あり";
                }
                // AviUtl2 writes the source end in seconds when splitting a movie.
                double pos_sec=0.0,end_sec=0.0;
                auto pos_s=item(L"再生位置");
                auto comma=pos_s.find(',');
                bool valid=parse_double_strict(pos_s.substr(0,comma),pos_sec)&&pos_sec>=0&&pos_sec<36000;
                if(comma!=std::string::npos){
                    auto next=pos_s.find(',',comma+1);
                    valid=valid&&next!=std::string::npos&&pos_s.substr(next)==",再生範囲,0"
                        &&parse_double_strict(pos_s.substr(comma+1,next-comma-1),end_sec)
                        &&(end_sec==0||(end_sec>pos_sec&&end_sec>pos_sec+(p.end-p.start)*s.seconds-0.001));
                }
                auto adjust=item(L"fps調整");
                if(clip_jumpable&&(!valid||(!adjust.empty()&&adjust!="0"))){
                    clip_jumpable=false;reason=L"再生位置の対応が不確か";
                }

                if(!clip_jumpable){
                    ++s.skipped;
                    if(s.reason.find(reason)==std::wstring::npos)s.reason+=L" "+reason;
                    continue;
                }
                // Group by identical local file
                Entry* target=nullptr;
                for(auto& e:s.entries){if(!e.manual_file&&e.file==file){target=&e;break;}}
                if(!target){
                    Entry ne;ne.file=file;ne.jumpable=true;
                    s.entries.push_back(std::move(ne));
                    target=&s.entries.back();
                }
                ++target->clip_count;
                {
                    int sf=std::max(p.start,s.range_first);
                    int sl=std::min(p.end,stop);
                    if(sf<=sl){
                        long long ms=std::llround(pos_sec*1000.0);
                        Segment seg;seg.file=file;seg.object=edit->get_object_id(o);
                        seg.layer=layer;seg.clip_start=p.start;seg.clip_end=p.end;
                        seg.seg_first=sf;seg.seg_last=sl;seg.clip_ms=ms;
                        seg.src_start=ms*0.001+(sf-p.start)*s.seconds;
                        seg.src_dur=(sl-sf+1)*s.seconds;
                        if(end_sec>0)seg.src_dur=std::min(seg.src_dur,end_sec-seg.src_start);
                        target->segments.push_back(seg);
                    }
                }
            }
        }
        auto earlier=[](const Segment& a,const Segment& b){
            return a.seg_first!=b.seg_first?a.seg_first<b.seg_first:a.layer<b.layer;
        };
        Entry all;all.jumpable=all.all=true;
        for(auto& e:s.entries){
            std::sort(e.segments.begin(),e.segments.end(),earlier);
            all.segments.insert(all.segments.end(),e.segments.begin(),e.segments.end());
        }
        if(!all.segments.empty()){
            std::sort(all.segments.begin(),all.segments.end(),earlier);
            s.entries.insert(s.entries.begin(),std::move(all));
        }
    }catch(...){s.failed=true;s.entries.clear();}
}
static std::wstring omitted(){
    return tscan.skipped?L"　対象外 "+to_wstring(tscan.skipped)+L" 配置（"+tscan.reason+L"）":L"";
}
static void select();
static std::wstring entry_label(const Entry& e){
    if(e.all)return L"タイムライン全素材　"+to_wstring(e.segments.size())+L" 配置";
    if(e.manual_file)return L"[ファイル指定・移動不可]　"+e.file.path.wstring();
    if(!e.jumpable)return L"[移動不可："+e.caution+L"]　"+e.file.path.wstring();
    if(e.segments.size()==1){
        const auto& g=e.segments[0];
        if(g.seg_first==g.clip_start&&g.seg_last==g.clip_end)
            return L"L"+to_wstring(g.layer+1)+L"　F"+to_wstring(g.clip_start)+L" ～ "+to_wstring(g.clip_end)+L"　"+e.file.path.wstring();
        return L"L"+to_wstring(g.layer+1)+L"　共通 F"+to_wstring(g.seg_first)+L" ～ "+to_wstring(g.seg_last)+L"　"+e.file.path.wstring();
    }
    return to_wstring(e.segments.size())+L"区間（共通 F"+to_wstring(e.segments.front().seg_first)+L" ～ "+to_wstring(e.segments.back().seg_last)+L"）　"+e.file.path.wstring();
}

static void reload(){
    reset();tscan={};SendMessageW(combo,CB_RESETCONTENT,0,0);EnableWindow(search,FALSE);
    scan_project=project.load();version=revision.load();
    editor->get_edit_info(&tscan.info,sizeof(tscan.info));
    if(tscan.info.select_range_start>=0&&tscan.info.select_range_end>=tscan.info.select_range_start&&tscan.info.select_range_start<=tscan.info.frame_max){
        tscan.has_range=true;
        tscan.range_first=tscan.info.select_range_start;
        tscan.range_last=std::min(tscan.info.select_range_end,tscan.info.frame_max);
    }else{
        tscan.has_range=false;
        tscan.range_first=0;
        tscan.range_last=std::max(0,tscan.info.frame_max);
    }
    if(editor->get_edit_state()!=EDIT_HANDLE::EDIT_STATE_EDIT||!editor->call_read_section_param(&tscan,collect_videos))
        return say(L"編集停止中に再取得してください。元ファイルを直接調べる場合は「ファイルを選択…」を使えます。");
    for(const auto& e:tscan.entries){
        auto label=entry_label(e);
        if(SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)label.c_str())<0){tscan={};SendMessageW(combo,CB_RESETCONTENT,0,0);return say(L"素材一覧を表示できません。範囲を絞ってください。");}
    }
    if(tscan.failed)return say(L"配置を取得できません。1万オブジェクト以内に範囲を絞ってください。");
    if(tscan.entries.empty())return say(L"この範囲に検索可能な動画がありません。"+omitted()+L"\r\n「ファイルを選択」は元動画全体のみ検索し、本体へ移動しません。");
    SendMessageW(combo,CB_SETCURSEL,0,0);select();
}

static void select(){
    reset();
    int i=(int)SendMessageW(combo,CB_GETCURSEL,0,0);
    if(i<0||i>=(int)tscan.entries.size())return;
    chosen=tscan.entries[i];
    range_first=tscan.range_first;range_last=tscan.range_last;
    range_explicit=tscan.has_range;seconds_per_frame=tscan.seconds;
    if(chosen.manual_file){
        say(L"直接指定（本体への移動は無効・元動画時刻のみ）\r\n"+chosen.file.path.wstring());
    }else if(chosen.all){
        say(std::wstring(range_explicit?L"選択範囲":L"シーン全体")+L" F"+to_wstring(range_first)+L" ～ "+to_wstring(range_last)+L"　"+to_wstring(chosen.segments.size())+L" 配置"+omitted()+L"\r\n検索後は分割やレイヤー移動に合わせて一覧を更新します。");
    }else if(!chosen.jumpable){
        say(L"タイムライン対応が不確か（"+chosen.caution+L"）なため、本体への移動は無効です。\r\n元動画全体の通知検索のみ行えます："+chosen.file.path.wstring());
    }else if(chosen.segments.size()==1){
        const auto& g=chosen.segments[0];
        bool clipped=(range_explicit&&(g.seg_first>range_first||g.seg_last<range_last));
        say(L"本体 F"+to_wstring(g.seg_first)+L" ～ "+to_wstring(g.seg_last)+L"　元動画 "+stamp(g.src_start)+L" ～ "+stamp(g.src_start+g.src_dur)
            +(clipped?L"（動画のある共通部分のみ）":L"")+L"\r\n"+chosen.file.path.wstring());
    }else{
        double total_sec=0;for(const auto& g:chosen.segments)total_sec+=g.src_dur;
        say(L"本体 "+to_wstring(chosen.segments.size())+L" クリップの共通部分（合計 "+stamp(total_sec)+L"）を検索します。\r\n"+chosen.file.path.wstring());
    }
    EnableWindow(search,TRUE);
}

static bool pick_manual_file(const fs::path& input){
    source::File f;
    if(!f.load(input))return false;
    reset();
    Entry e;e.file=f;e.jumpable=false;e.manual_file=true;e.caution=L"ファイル直接指定";
    tscan.entries.push_back(std::move(e));
    auto label=entry_label(tscan.entries.back());
    int idx=(int)SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)label.c_str());
    if(idx<0)return false;
    SendMessageW(combo,CB_SETCURSEL,idx,0);
    select();
    return true;
}

static void browse_file(){
    wchar_t buf[32768]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize=sizeof(ofn);
    ofn.hwndOwner=panel;
    ofn.lpstrFilter=L"動画ファイル\0*.mp4;*.mkv;*.mov;*.avi;*.webm;*.m4v;*.ts;*.mpg;*.flv;*.wmv\0すべてのファイル\0*.*\0";
    ofn.lpstrFile=buf;
    ofn.nMaxFile=32768;
    ofn.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
    if(!GetOpenFileNameW(&ofn))return;
    if(!pick_manual_file(fs::path(buf)))
        say(L"指定した動画ファイルを開けません。ローカルの通常ファイルを選んでください。");
}

struct Verify{int frame=-1;int layer=0;bool ok=false;EDIT_INFO info{};};
static void verify(void* data,EDIT_SECTION* edit){
    auto& v=*static_cast<Verify*>(data);
    TimelineScan now;now.info=v.frame<0?v.info:*edit->info;
    if(scan_project!=project.load()||now.info.frame_max!=tscan.info.frame_max||version!=revision.load()||now.info.scene_id!=tscan.scene||now.info.rate!=tscan.rate||now.info.scale!=tscan.scale)return;
    if(range_explicit&&(now.info.select_range_start!=tscan.info.select_range_start||now.info.select_range_end!=tscan.info.select_range_end))return;
    if(!range_explicit&&(now.info.select_range_start>=0&&now.info.select_range_end>=now.info.select_range_start))return;
    now.has_range=range_explicit;now.range_first=range_first;now.range_last=range_last;
    collect_videos(&now,edit);
    const Entry* matched=nullptr;
    for(const auto& e:now.entries){if(e.all==chosen.all&&e.file==chosen.file){matched=&e;break;}}
    if(now.failed||!matched||!matched->jumpable||matched->segments!=chosen.segments||version!=revision.load())return;
    if(v.frame>=0){
        bool in_seg=false;
        for(const auto& g:chosen.segments){if(g.layer==v.layer&&v.frame>=g.seg_first&&v.frame<=g.seg_last){in_seg=true;break;}}
        if(!in_seg)return;
        edit->set_cursor_layer_frame(v.layer,v.frame);
    }
    v.ok=true;
}
static bool valid(int frame=-1,int layer=0){
    if(chosen.manual_file){
        if(frame>=0)return false;
        source::File now;
        if(now.load(chosen.file.path)&&now==chosen.file)return true;
        EnableWindow(search,FALSE);
        say(L"指定したファイルが見つからないか更新されました。選び直してください。");return false;
    }
    if(!chosen.jumpable){
        if(frame>=0)return false;
        source::File now;
        if(version==revision.load()&&now.load(chosen.file.path)&&now==chosen.file)return true;
        EnableWindow(search,FALSE);
        say(L"編集内容または元ファイルが変わりました。「再取得」から選び直してください。");return false;
    }
    Verify v{frame,layer};editor->get_edit_info(&v.info,sizeof(v.info));
    if(editor->get_edit_state()==EDIT_HANDLE::EDIT_STATE_EDIT&&(frame<0?editor->call_read_section_param(&v,verify):editor->call_edit_section_param(&v,verify))&&v.ok)return true;
    EnableWindow(jump,FALSE);EnableWindow(search,FALSE);
    say(L"範囲・配置・動画の対応を確認できません。停止して「再取得」から選び直してください。");return false;
}

static void launch(){
    reset();
    std::wstring qerr;
    if(query_box){
        wchar_t qbuf[256]{};GetWindowTextW(query_box,qbuf,256);
        if(!parse_query(qbuf,multi_only,qerr))return say(qerr);
    }else multi_only=false;
    if(!valid())return;
    wchar_t py[32768]{};
    GetPrivateProfileStringW(L"KillLogFinder",L"python",L"",py,32768,(plugin_directory()/L"KillLogFinder.ini").c_str());
    auto script=plugin_directory()/L"timeline.py";
    auto dir=script.parent_path();
    double total_dur=0;
    for(auto& g:chosen.segments)total_dur+=g.src_dur;
    if(total_dur>14400)return say(L"合計4時間以内の範囲に分けてください。");
    warnings=chosen.manual_file?L"":omitted();
    output=fs::temp_directory_path()/(L"SubNotice-"+to_wstring(GetCurrentProcessId())+L"-"+to_wstring(GetTickCount64())+L"-"+to_wstring(++serial)+L".txt");
    if(fs::exists(output)){output.clear();return say(L"一時ファイルが重複しました。再試行してください。");}
    manifest=output;manifest+=L".ranges";
    std::ostringstream spec;spec.precision(16);
    if(chosen.manual_file)spec<<"0\t0\t"<<chosen.file.path.u8string()<<"\n";
    for(auto& g:chosen.segments)spec<<g.src_start<<"\t"<<g.src_dur<<"\t"<<g.file.path.u8string()
        <<"\t"<<g.layer<<"\t"<<g.seg_first<<"\t"<<g.seg_last<<"\n";
    auto bytes=spec.str();
    auto f=CreateFileW(manifest.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY,nullptr);
    if(f==INVALID_HANDLE_VALUE){manifest.clear();stop();return say(L"区間情報を書き込めません。");}
    DWORD written=0;
    bool saved=WriteFile(f,bytes.data(),(DWORD)bytes.size(),&written,nullptr)&&written==bytes.size();
    CloseHandle(f);
    if(!saved){stop();return say(L"区間情報を書き込めません。");}
    auto cmd=quote(py)+L" -I -B "+quote(script.wstring())+L" "+quote(manifest.wstring())+L" "+quote(output.wstring());
    group=CreateJobObjectW(nullptr,nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};lim.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    if(!group||!SetInformationJobObject(group,JobObjectExtendedLimitInformation,&lim,sizeof(lim))||
       !CreateProcessW(py,cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED|BELOW_NORMAL_PRIORITY_CLASS,nullptr,dir.c_str(),&si,&pi)){
        stop();return say(L"検索を開始できません。撃破ログ検索のPython設定を確認してください。");}
    process=pi.hProcess;
    if(!AssignProcessToJobObject(group,process)||ResumeThread(pi.hThread)==DWORD(-1)){
        TerminateProcess(process,1);CloseHandle(pi.hThread);stop();return say(L"検索プロセスを管理できません。");}
    CloseHandle(pi.hThread);EnableWindow(combo,FALSE);EnableWindow(refresh,FALSE);
    if(browse)EnableWindow(browse,FALSE);
    if(query_box)EnableWindow(query_box,FALSE);
    SetWindowTextW(search,L"検索を中止");
    say(multi_only?L"画面下の連続撃破通知を検索中…":L"画面下の通知を検索中…");
    SetTimer(panel,2,500,nullptr);
}

static void render(std::vector<RawHit>& hits,int last_n){
    rows.clear();SendMessageW(list,LB_RESETCONTENT,0,0);
    std::stable_sort(hits.begin(),hits.end(),[](const auto& a,const auto& b){return a.src_t<b.src_t;});
    int total_notices=0,shown_notices=0;
    for(size_t idx=0;idx<hits.size();++idx){
        const auto& rh=hits[idx];
        total_notices+=rh.h;
        bool streak=(rh.h>=2)||
            (idx>0 && std::abs(rh.src_t-hits[idx-1].src_t)<=5.05)||
            (idx+1<hits.size() && std::abs(hits[idx+1].src_t-rh.src_t)<=5.05);
        if(multi_only&&!streak)continue;
        double t=rh.n/5.0;
        HitRow hr;
        hr.key=rh.key;hr.jumpable=chosen.jumpable;
        std::wstring row;
        if(chosen.jumpable){
            const auto& g=chosen.segments[rh.sid];
            int frame=rh.key<0?g.seg_first+int(std::llround(t/seconds_per_frame)):int(std::llround(rh.src_t/seconds_per_frame));
            if(frame>g.seg_last)frame=g.seg_last;
            hr.frame=frame;hr.layer=g.layer;
            row=L"L"+to_wstring(g.layer+1)+L"　F"+to_wstring(frame)+L"　"+stamp(frame*seconds_per_frame)+L"　元 "+stamp(rh.key<0?g.src_start+t:anchors[rh.key].source_time)+L"　F"+to_wstring(std::max(g.seg_first,frame-int(5/seconds_per_frame)))+L" ～ "+to_wstring(std::min(g.seg_last,frame+int(2/seconds_per_frame)));
        }else{
            double end_est=(last_n+1)/5.0;
            hr.frame=-1;hr.layer=0;
            row=L"元 "+stamp(t)+L"　 （移動不可）　"+stamp(std::max(0.,t-5.))+L" ～ "+stamp(std::min(end_est,t+2.));
        }
        if(rh.h>1)row+=L"　同時 "+to_wstring(rh.h)+L" 件";
        else if(multi_only&&streak)row+=L"　連続";
        hr.label=row;
        if(SendMessageW(list,LB_ADDSTRING,0,(LPARAM)row.c_str())>=0){
            rows.push_back(std::move(hr));
            shown_notices+=rh.h;
        }else{reset();return say(L"全候補を表示できません。範囲を絞ってください。");}
    }
    std::wstring jump_note=chosen.jumpable?L"":L"（本体移動不可・元動画時刻のみ）";
    if(multi_only){
        if(rows.empty()){
            say(L"連続撃破は見つかりませんでした（単発の撃破通知 "+to_wstring(total_notices)+L" 件）"+jump_note+L"\r\n通知時刻は推定です。見逃し・誤検出があります。映像で確認してください。");
        }else{
            say(L"連続撃破を抽出　"+to_wstring(rows.size())+L" 箇所（通知 "+to_wstring(shown_notices)+L" / 全 "+to_wstring(total_notices)+L" 件）"+jump_note+L"\r\n通知時刻は推定です。見逃し・誤検出があります。映像で確認してください。");
        }
    }else{
        say(L"検索完了　"+to_wstring(rows.size())+L" 区間（通知 "+to_wstring(total_notices)+L" 件）"+jump_note+L"\r\n通知時刻は推定です。見逃し・誤検出があります。映像で確認してください。");
    }
    if(!warnings.empty())say(control_text(note)+L"\r\n"+warnings);
    EnableWindow(jump,chosen.jumpable&&!rows.empty());

    for(size_t i=0;i<rows.size();++i)
        if(selection>=0&&rows[i].key==selection)SendMessageW(list,LB_SETCURSEL,i,0);
    if(selection>=0&&SendMessageW(list,LB_GETCURSEL,0,0)==LB_ERR)EnableWindow(jump,FALSE);
}

#include "NoticeFollow.h"

static void poll(){
    if(!process)return;
    if(!chosen.manual_file&&version!=revision.load()){stop();reset();return say(L"編集内容が変わったため中止しました。再取得し直してください。");}
    DWORD code=0;if(!GetExitCodeProcess(process,&code))code=23;
    std::ifstream in(output);
    int sid=0,n=0,h=0,last_sid=-1,last_n=-1;

    std::vector<RawHit> hits;
    int max_seg=chosen.jumpable?(int)chosen.segments.size():1;
    int failed=0;
    std::wstring failedAt;
    while(in>>sid>>n>>h){
        if(h==-1&&sid>=0&&sid<max_seg){
            ++failed;last_sid=sid;last_n=0;
            while(!hits.empty()&&hits.back().sid==sid)hits.pop_back();
            if(chosen.jumpable&&failed==1)failedAt=L"（先頭 F"+to_wstring(chosen.segments[sid].seg_first)+L"）";
            continue;
        }
        if(sid<0||sid>=max_seg||n<0||n>72000||h<0||h>12||(sid==last_sid&&n<last_n)||(sid<last_sid)){code=22;break;}
        last_sid=sid;last_n=n;
        if(code==0&&h>0){
            if(chosen.jumpable&&n/5.0>=chosen.segments[sid].src_dur)continue;
            double src_t=(chosen.jumpable?chosen.segments[sid].seg_first*seconds_per_frame:0.0)+n/5.0;
            hits.push_back({sid,n,h,src_t});
        }
    }
    in.close();
    if(code==STILL_ACTIVE){
        double cur_t=last_sid>=0?((chosen.jumpable?chosen.segments[last_sid].src_start:0.0)+std::max(0,last_n)/5.0):0.0;
        say(L"検索中　"+to_wstring(last_sid+1)+L" / "+to_wstring(max_seg)+L" 配置　元動画 "+stamp(cur_t)+L" 付近　毎秒5回・画面下");return;}
    stop();
    if(code||last_sid<0){
        reset();return say(code==12?L"検出処理を起動できません。":code==21?L"映像トラック・開始時刻・長さ（4時間以内）を確認できません。単一映像の通常ファイルを選んでください。":L"映像の読み取りに失敗しました。FFmpegとファイル形式を確認してください。");}
    if(!valid())return;

    if(failed==max_seg)return say(L"全区間で映像を読めません。開始時刻・長さ・映像トラックを確認してください。"+failedAt+warnings);
    if(failed)warnings+=L"　読取失敗 "+to_wstring(failed)+L" 区間"+failedAt;
    if(chosen.jumpable&&!hits.empty()){
        original=chosen.segments;
        for(auto& hit:hits){
            const auto& g=original[hit.sid];
            hit.key=(int)anchors.size();
            int frame=std::min(g.seg_last,g.seg_first+int(std::llround(hit.n/5.0/seconds_per_frame)));
            anchors.push_back({hit.sid,hit.h,g.src_start+hit.n/5.0,g.object,g.clip_start,g.clip_end,frame});
        }
        SetTimer(panel,3,300,nullptr);
    }
    render(hits,last_n);
}

static void handle(int id,int code){
    if(visible){
        if(id==121&&!process)reload();
        if(id==128&&!process)browse_file();
        if(id==122&&code==CBN_SELCHANGE&&!process)select();
        if(id==123){if(process){stop();reset();say(L"検索を中止しました。");}else if(IsWindowEnabled(search))launch();}
        if(id==125||(id==124&&(code==LBN_DBLCLK||code==LBN_SELCHANGE))){
            int i=(int)SendMessageW(list,LB_GETCURSEL,0,0);
            if(id==125&&i<0&&selection<0&&!rows.empty()){i=0;SendMessageW(list,LB_SETCURSEL,0,0);}
            if(!process&&i>=0&&i<(int)rows.size()){
                selection=rows[i].key;
                if(selection>=0){
                    if(!follow(true))return;
                    i=(int)SendMessageW(list,LB_GETCURSEL,0,0);
                    if(i<0||i>=(int)rows.size()||rows[i].key!=selection)return;
                }
                if(!rows[i].jumpable){
                    EnableWindow(jump,FALSE);
                    say(L"タイムライン対応が不確かなため本体へ移動できません。元動画の時刻を目安にしてください。");
                }else if(valid(rows[i].frame,rows[i].layer)){
                    EnableWindow(jump,TRUE);
                    say(L"移動しました　"+rows[i].label+L"\r\n選択範囲・字幕・動画配置は変更していません。"+warnings+L"");
                }
            }
        }
    }
}

template<class F>static void init(F control){
    control(L"STATIC",L"自分の撃破通知を検索します。字幕や配置は変更しません。",0,12,10,593,22,0);
    refresh=control(L"BUTTON",L"再取得",BS_PUSHBUTTON,12,39,88,28,121);
    browse=control(L"BUTTON",L"ファイルを選択…",BS_PUSHBUTTON,104,39,112,28,128);
    combo=control(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL,220,41,385,240,122);
    SendMessageW(combo,CB_SETDROPPEDWIDTH,850,0);
    control(L"STATIC",L"探す場面",0,12,75,68,20,0);
    query_box=control(L"EDIT",L"敵を倒したシーン",WS_BORDER|ES_AUTOHSCROLL,82,72,523,23,127);
    SendMessageW(query_box,EM_SETLIMITTEXT,120,0);
    control(L"STATIC",L"レイヤー・フレーム　 本体時刻　 元動画時刻　 候補範囲（配置内）",0,12,100,595,18,0);
    list=control(L"LISTBOX",L"",WS_BORDER|WS_VSCROLL|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,12,120,593,91,124);
    search=control(L"BUTTON",L"通知を検索",BS_PUSHBUTTON,12,217,150,28,123);
    jump=control(L"BUTTON",L"選んだ通知へ移動",BS_PUSHBUTTON,175,217,200,28,125);
    note=control(L"STATIC",L"",0,12,254,595,90,126);
    EnableWindow(search,FALSE);EnableWindow(jump,FALSE);
    say(L"動画を配置して「再取得」を押してください。");
}
}
