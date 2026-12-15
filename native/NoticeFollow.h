#pragma once
// Included inside notices. Keep the original detections even if a delete or
// a range change temporarily removes all destinations (including on Undo).
static bool follow(bool before_jump=false){
    static bool busy=false;
    if(busy||!visible||process||anchors.empty())return false;
    busy=true;
    struct Guard { bool& flag; ~Guard(){flag=false;} } guard{busy};
    if(scan_project!=project.load()){
        reset();EnableWindow(search,FALSE);
        say(L"プロジェクトが変わりました。再取得して検索してください。");
        return false;
    }
    if(editor->get_edit_state()!=EDIT_HANDLE::EDIT_STATE_EDIT)return false;
    const auto rev=revision.load();
    TimelineScan now;
    editor->get_edit_info(&now.info,sizeof(now.info));
    auto& info=now.info;
    if(info.scene_id!=tscan.scene||info.rate!=tscan.rate||info.scale!=tscan.scale){
        reset();EnableWindow(search,FALSE);
        say(L"シーンまたはフレームレートが変わりました。再取得して検索してください。");
        return false;
    }
    now.has_range=info.select_range_start>=0&&info.select_range_end>=info.select_range_start&&info.select_range_start<=info.frame_max;
    now.range_first=now.has_range?info.select_range_start:0;
    now.range_last=now.has_range?std::min(info.select_range_end,info.frame_max):std::max(0,info.frame_max);
    const bool changed=version!=rev||info.frame_max!=tscan.info.frame_max||
        info.layer_max!=tscan.info.layer_max||range_explicit!=now.has_range||
        range_first!=now.range_first||range_last!=now.range_last;
    if(!changed&&!before_jump)return true;
    if(!editor->call_read_section_param(&now,collect_videos)||now.failed||
       rev!=revision.load()||scan_project!=project.load()){
        version=~uint64_t(0);EnableWindow(jump,FALSE);
        say(L"配置を確認中です。編集停止後に再確認します。");
        return false;
    }
    int index=-1;
    for(size_t i=0;i<now.entries.size();++i){
        auto& e=now.entries[i];
        if(e.all==chosen.all&&e.file==chosen.file){index=(int)i;break;}
    }
    if(anchors.empty()||process||!visible)return false;
    if(!changed&&index>=0&&now.entries[index].segments==chosen.segments)return true;
    int selected=(int)SendMessageW(list,LB_GETCURSEL,0,0);
    if(selected>=0&&selected<(int)rows.size())selection=rows[selected].key;
    tscan=std::move(now);version=rev;
    range_explicit=tscan.has_range;range_first=tscan.range_first;range_last=tscan.range_last;
    SendMessageW(combo,CB_RESETCONTENT,0,0);
    for(const auto& e:tscan.entries)
        SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)entry_label(e).c_str());
    SendMessageW(combo,CB_SETCURSEL,index,0);
    EnableWindow(search,index>=0);
    if(index>=0)chosen=tscan.entries[index];
    else chosen.segments.clear();

    // Index by source time so an edit does not require comparing every hit
    // with every unrelated segment. The source interval is half-open.
    std::multimap<double,int> times;
    for(int k=0;k<(int)anchors.size();++k)times.emplace(anchors[k].source_time,k);
    struct Match { int sid=-1,frame=0,count=0; bool known=false; };
    std::vector<Match> matches(anchors.size());
    for(int sid=0;sid<(int)chosen.segments.size();++sid){
        const auto& g=chosen.segments[sid];
        const double end=g.src_start+g.src_dur;
        for(auto it=times.lower_bound(g.src_start-1e-8);it!=times.end()&&it->first<end-1e-8;++it){
            const int key=it->second;
            const auto& a=anchors[key];
            const auto& old=original[a.sid];
            if(!(old.file==g.file))continue;
            int frame=g.seg_first+int(std::llround((a.source_time-g.src_start)/seconds_per_frame));
            if(frame<g.seg_first||frame>g.seg_last)continue;
            auto& m=matches[key];
            ++m.count;
            bool known=g.object&&(g.object==old.object||g.object==a.owner);
            // A split can allocate a new ID. Only inherit a child at the
            // exact original timeline frame, never the nearest surviving edge.
            if(known||(!m.known&&frame==a.frame&&g.clip_start>=a.first&&
                       g.clip_end<=a.last&&(g.clip_start>a.first||g.clip_end<a.last))){
                m.sid=sid;m.frame=frame;m.known=known;
            }
        }
    }
    std::vector<RawHit> hits;
    int ambiguous=0;
    for(int k=0;k<(int)anchors.size();++k){
        auto& a=anchors[k];
        const auto& m=matches[k];
        if(m.count>1&&!m.known){++ambiguous;continue;}
        if(m.sid<0)continue;
        const auto& destination=chosen.segments[m.sid];
        a.owner=destination.object;
        a.first=destination.clip_start;a.last=destination.clip_end;a.frame=m.frame;
        hits.push_back({m.sid,0,a.count,m.frame*seconds_per_frame,k});
    }
    warnings=omitted();
    if(hits.size()<anchors.size())warnings+=L"　対応なし "+to_wstring(anchors.size()-hits.size())+L" 件（削除・範囲外・対象外など）";
    if(ambiguous)warnings+=L"　複製の区別不可 "+to_wstring(ambiguous)+L" 件";
    render(hits,0);
    say(L"配置を更新　検索済みの通知 "+to_wstring(rows.size())+L" 行"+warnings+
        L"\r\n追加した映像を調べる場合は「通知を検索」を押してください。");
    return true;
}
