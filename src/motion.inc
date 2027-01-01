void endTransition() {
    if (!desk.scene.active())return;
    KillTimer(hwnd,8);
    desk.scene.finish();
    if(landing)visible.revisions.assign(visible.rows,++generation);
    InvalidateRect(surface,nullptr,FALSE);
}
void advanceTransition() {
    auto &s=desk.scene;
    if(!s.active())return;
    auto elapsed=GetTickCount64()-s.began;
    if(!landing || desk.overlay || !IsWindowVisible(surface) || elapsed>=unsigned(s.duration)){
        endTransition();return;
    }
    try {
        auto [split,alpha]=desk.engine().transition(visible.cols,s.kind,double(elapsed)/s.duration);
        auto marker=split*256+alpha;
        if(s.previous==marker)return;
        s.step(visible,split,alpha,++generation);
        s.previous=marker;
        InvalidateRect(surface,nullptr,FALSE);
    } catch (...) {endTransition();}
}
void animateFrom(Frame before) {
    if(before.cells.empty() || before.cols!=visible.cols || before.rows!=visible.rows)return;
    auto profile=desk.settings.current(desk.page==4);
    if(!profile.motion || !profile.duration || !IsWindowVisible(surface))return;
    BOOL enabled=TRUE;
    if(SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0) && !enabled)return;
    if(!SetTimer(hwnd,8,16,nullptr))return;
    auto &s=desk.scene;
    s.from=std::move(before);
    s.kind=profile.motion;s.duration=profile.duration;
    s.began=GetTickCount64();
    advanceTransition();
}
