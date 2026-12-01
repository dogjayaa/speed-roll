// Native settings view. Coordinates are in 96-DPI logical pixels.
namespace studio {
constexpr COLORREF paper = RGB(255,255,255), ink = RGB(25,40,44), muted = RGB(77,95,99),
    rule = RGB(215,225,224), soft = RGB(241,246,245), teal = RGB(0,102,93),
    pale = RGB(223,243,237), graph = RGB(27,46,49), grid = RGB(57,80,82),
    mint = RGB(120,230,198), amber = RGB(255,199,113);

struct Field { int id; const wchar_t *name, *unit, *tip; double lo, hi, step; };
constexpr Field fields[] = {
    {IDC_EDIT_FAST,L"快滚阈值",L"ms",L"每格耗时低于此值才计入快滚。",1,5000,5},
    {IDC_EDIT_MIN_TICKS,L"触发距离",L"格",L"达到此连续快滚距离后开始加速。",1,24,1},
    {IDC_EDIT_MAX,L"最大倍率",L"倍",L"最快滚动时允许的最高倍率。",1,100,0.5},
    {IDC_EDIT_CURVE,L"曲线指数",L"",L"指数越大，越接近快速滚动时才会明显加速。",0.1,10,0.1},
    {IDC_EDIT_HORIZONTAL,L"横滚倍率",L"倍",L"按住后退键时的横向滚动倍率。",0.1,20,0.1}
};
struct Profile { const wchar_t* name; double fast; int ticks; double maximum, power; };
constexpr Profile profiles[] = {{L"轻柔",80,4,4,2.2},{L"标准",100,3,8,1.8},{L"迅捷",130,2,12,1.4}};
constexpr int labelFirst = 3100;
RECT box(int x,int y,int w,int h) {return {Scale(x),Scale(y),Scale(x+w),Scale(y+h)};}
void block(HDC dc, RECT r, COLORREF color) {
    SetDCBrushColor(dc,color); FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void panel(HDC dc, RECT r, int radius, COLORREF fill, COLORREF edge) {
    auto b=SelectObject(dc,GetStockObject(DC_BRUSH)); auto p=SelectObject(dc,GetStockObject(DC_PEN));
    SetDCBrushColor(dc,fill); SetDCPenColor(dc,edge);
    RoundRect(dc,r.left,r.top,r.right,r.bottom,Scale(radius*2),Scale(radius*2));
    SelectObject(dc,p); SelectObject(dc,b);
}
void text(HDC dc,RECT r,const std::wstring& s,HFONT font,COLORREF color,UINT align=DT_LEFT) {
    auto old=SelectObject(dc,font); SetBkMode(dc,TRANSPARENT); SetTextColor(dc,color);
    DrawTextW(dc,tr(s.c_str()),-1,&r,align|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
    SelectObject(dc,old);
}
void line(HDC dc,int x1,int y1,int x2,int y2,COLORREF color,int width=1) {
    HPEN pen=CreatePen(PS_SOLID,std::max(1,Scale(width)),color);
    auto old=SelectObject(dc,pen); MoveToEx(dc,Scale(x1),Scale(y1),nullptr);
    LineTo(dc,Scale(x2),Scale(y2)); SelectObject(dc,old); DeleteObject(pen);
}
bool number(int id,double& v) {return ParseDouble(GetControlText(g_settingsWindow,id),v);}
bool matches(const Profile& p) {
    double a,b,c,d;
    return number(IDC_EDIT_FAST,a)&&number(IDC_EDIT_MIN_TICKS,b)&&number(IDC_EDIT_MAX,c)&&
           number(IDC_EDIT_CURVE,d)&&a==p.fast&&b==p.ticks&&c==p.maximum&&d==p.power;
}
bool dirty() {
    const double original[]{g_config.fastThreshold,double(g_config.minFastTicks),g_config.maxMultiplier,
                            g_config.curvePower,g_config.horizontalMultiplier};
    for (size_t i=0;i<std::size(fields);++i) {
        double v; if (!number(fields[i].id,v)||v!=original[i]) return true;
    }
    return (IsDlgButtonChecked(g_settingsWindow,IDC_CHK_ZOOM)==BST_CHECKED)!=g_config.preventZoomOverrun ||
           (IsDlgButtonChecked(g_settingsWindow,IDC_CHK_AUTOSTART)==BST_CHECKED)!=g_autoStart ||
           ParseBlacklist(GetControlText(g_settingsWindow,IDC_EDIT_BLACKLIST))!=g_config.disabledProcesses;
}
void drawGraph(HDC dc) {
    const int x=432,w=352;
    panel(dc,box(x,88,w,235),7,graph,graph);
    text(dc,box(452,99,160,28),L"加速响应",g_headerFont,paper);
    double max=0, power=0, threshold=0;
    bool valid=number(IDC_EDIT_MAX,max)&&max>=1&&max<=100&&number(IDC_EDIT_CURVE,power)&&
               power>=0.1&&power<=10&&number(IDC_EDIT_FAST,threshold)&&threshold>=1&&threshold<=5000;
    if (!valid) { text(dc,box(448,170,320,42),L"等待有效参数",g_uiFont,mint,DT_CENTER); return; }
    text(dc,box(648,99,115,28),FormatDouble(max)+L"×",g_metricFont,mint,DT_RIGHT);
    constexpr int l=490,r=755,t=153,b=268;
    const double top=std::max(2.0,max);
    for(int n=0;n<=4;++n) {
        int yy=t+(b-t)*n/4;
        line(dc,l,yy,r,yy,grid);
        if(n==0||n==2||n==4)
            text(dc,box(444,yy-9,38,18),FormatDouble(1+(top-1)*(4-n)/4)+L"×",g_tinyFont,RGB(192,211,207),DT_RIGHT);
        int xx=l+(r-l)*n/4; line(dc,xx,t,xx,b,grid);
    }
    POINT pts[82]{};
    for (int i=0;i<=80;++i) {
        const double f=i/80.0;
        pts[i]={Scale(l+int(std::lround((r-l)*f))),
                Scale(b-int(std::lround((b-t)*(max-1)/(top-1)*std::pow(f,power))))};
    }
    HPEN pen=CreatePen(PS_SOLID,std::max(1,Scale(3)),mint);
    auto old=SelectObject(dc,pen); Polyline(dc,pts,81); SelectObject(dc,old); DeleteObject(pen);
    RECT dot{pts[80].x-Scale(4),pts[80].y-Scale(4),pts[80].x+Scale(5),pts[80].y+Scale(5)};
    panel(dc,dot,5,amber,graph);
    text(dc,box(486,278,116,24),FormatDouble(threshold)+L" ms",g_subtitleFont,RGB(201,218,215));
    text(dc,box(570,278,110,24),L"单格耗时",g_subtitleFont,RGB(201,218,215),DT_CENTER);
    text(dc,box(700,278,60,24),L"0 ms",g_subtitleFont,RGB(201,218,215),DT_RIGHT);
}

HWND control(const wchar_t* cls,const wchar_t* label,int id,int x,int y,int w,int h,DWORD style) {
    HWND c=CreateWindowExW(0,cls,tr(label),WS_CHILD|style,Scale(x),Scale(y),Scale(w),Scale(h),
         g_settingsWindow,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),g_instance,nullptr);
    if(c && *label && id!=IDC_LANGUAGE) g_captions.push_back({c,label,false});
    SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(g_uiFont),FALSE); return c;
}
HWND button(const wchar_t* name,int id,int x,int y,int w,int h) {
    HWND c=control(L"BUTTON",name,id,x,y,w,h,WS_TABSTOP|BS_OWNERDRAW);
    SetWindowSubclass(c,FlatButtonSubclass,1,0); return c;
}
void visible(int id,bool show) {
    if(HWND c=GetDlgItem(g_settingsWindow,id)) ShowWindow(c,show?SW_SHOWNA:SW_HIDE);
}
} // namespace studio

void SelectSettingsPage(int page) {
    using namespace studio;
    g_settingsPage=page;
    for (int i=0;i<5;++i) {
        visible(fields[i].id,!page); visible(labelFirst+i,!page);
        visible(IDC_STEP_FIRST+i*2,!page); visible(IDC_STEP_FIRST+i*2+1,!page);
    }
    for(int id=IDC_PROFILE_SOFT;id<=IDC_PROFILE_FAST;++id) visible(id,!page);
    for(int id:{IDC_CHK_ZOOM,IDC_CHK_AUTOSTART,IDC_EDIT_BLACKLIST}) visible(id,page!=0);
    PopSettingsTooltip();
    RedrawWindow(g_settingsWindow,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}

bool SettingsButton(int id) {
    using namespace studio;
    if(id==IDC_LANGUAGE) {
        ui::english=!ui::english;
        PopSettingsTooltip();
        for(const auto& b:g_captions) {
            if(!b.tooltip) SetWindowTextW(b.window,tr(b.zh));
            else {
                TOOLINFOW tool{}; tool.cbSize=TTTOOLINFOW_V2_SIZE; tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS;
                tool.hwnd=g_settingsWindow; tool.uId=reinterpret_cast<UINT_PTR>(b.window);
                tool.lpszText=const_cast<LPWSTR>(tr(b.zh));
                SendMessageW(g_tooltipWindow,TTM_UPDATETIPTEXTW,0,reinterpret_cast<LPARAM>(&tool));
            }
        }
        SetWindowTextW(g_settingsWindow,tr(L"speed roll 设置"));
        SetControlText(g_settingsWindow,IDC_LANGUAGE,ui::english?L"简体中文":L"English");
        UpdateTrayTooltip();
        RedrawWindow(g_settingsWindow,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
        if(!WritePrivateProfileStringW(kIniSection,L"Language",ui::english?L"en":L"zh-CN",g_configPath.c_str()))
            ShowToast(tr(L"无法保存语言偏好"));
        return true;
    }
    if(id==IDC_CHK_AUTOSTART && g_packaged) {
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(g_settingsWindow,L"open",L"ms-settings:startupapps",nullptr,nullptr,SW_SHOWNORMAL))<=32)
            ShowToast(tr(L"无法打开 Windows 启动设置"));
        return true;
    }
    if(id==IDC_PAGE_TUNE||id==IDC_PAGE_GENERAL) {SelectSettingsPage(id==IDC_PAGE_GENERAL); return true;}
    if(id==IDC_MODE) {ToggleHyperMode(); InvalidateRect(GetDlgItem(g_settingsWindow,id),nullptr,TRUE); return true;}
    if(id>=IDC_PROFILE_SOFT && id<=IDC_PROFILE_FAST) {
        const auto& p=profiles[id-IDC_PROFILE_SOFT];
        const double values[]{p.fast,double(p.ticks),p.maximum,p.power};
        for(int i=0;i<4;++i) SetControlText(g_settingsWindow,fields[i].id,FormatDouble(values[i]));
        return true;
    }
    if(id>=IDC_STEP_FIRST && id<IDC_STEP_FIRST+10) {
        const auto& f=fields[(id-IDC_STEP_FIRST)/2];
        double v=f.lo;
        if(!number(f.id,v)) v=f.lo;
        v=std::clamp(v+((id-IDC_STEP_FIRST)%2?f.step:-f.step),f.lo,f.hi);
        SetControlText(g_settingsWindow,f.id,FormatDouble(v)); return true;
    }
    return false;
}

void DrawOwnerButton(const DRAWITEMSTRUCT* item) {
    using namespace studio;
    if(!item || item->CtlType!=ODT_BUTTON) return;
    const int id=item->CtlID; HDC dc=item->hDC; RECT r=item->rcItem;
    const bool hot=GetWindowLongPtrW(item->hwndItem,GWLP_USERDATA)!=0;
    const bool pressed=(item->itemState&ODS_SELECTED)!=0;
    bool nav=id==IDC_PAGE_TUNE||id==IDC_PAGE_GENERAL;
    bool profile=id>=IDC_PROFILE_SOFT&&id<=IDC_PROFILE_FAST;
    bool active=(nav && id==IDC_PAGE_TUNE+g_settingsPage)||
                (profile&&matches(profiles[id-IDC_PROFILE_SOFT]));
    bool step=id>=IDC_STEP_FIRST&&id<IDC_STEP_FIRST+10;
    bool primary=id==IDC_BTN_SAVE, mode=id==IDC_MODE;
    COLORREF fill=primary?teal:active?pale:hot?soft:paper;
    if(mode) fill=g_hyperMode&&!g_config.globalDisabled?pale:soft;
    if(pressed) fill=primary?RGB(0,76,71):RGB(207,228,222);
    block(dc,r,paper);
    panel(dc,r,step?2:5,fill,primary?fill:mode||nav||step||id==IDC_BTN_RESET?fill:active?teal:rule);
    wchar_t label[64]{}; GetWindowTextW(item->hwndItem,label,64);
    std::wstring shown=mode?(g_config.globalDisabled?L"已暂停":g_hyperMode?L"极速模式":L"普通模式"):label;
    if(mode) {
        int cy=(r.top+r.bottom)/2;
        panel(dc,{Scale(11),cy-Scale(3),Scale(18),cy+Scale(4)},4,
              g_config.globalDisabled?muted:teal,fill);
        r.left+=Scale(13);
    }
    text(dc,r,shown,step?g_headerFont:g_uiFont,primary?paper:active||mode?teal:ink,DT_CENTER);
    if ((item->itemState&ODS_FOCUS) && !(item->itemState&ODS_NOFOCUSRECT)) {
        RECT f=item->rcItem; InflateRect(&f,-Scale(3),-Scale(3)); DrawFocusRect(dc,&f);
    }
}

void PaintSettingsBackground(HDC dc,const RECT& client) {
    using namespace studio;
    block(dc,client,paper);
    panel(dc,box(30,16,29,29),7,teal,teal);
    for(int i=0;i<3;++i) line(dc,36+i*6,36,41+i*6,25,i==2?amber:paper,2);
    text(dc,box(69,9,150,43),L"speed roll",g_metricFont,ink);
    block(dc,box(0,61,kSettingsWidth,1),rule);
    if(!g_settingsPage) {
        text(dc,box(32,82,350,36),L"滚动调校",g_titleFont,ink);
        text(dc,box(32,126,70,31),L"手感预设",g_subtitleFont,muted);
        for(int i=0;i<5;++i) {
            const int y=178+i*51;
            line(dc,32,y-6,398,y-6,rule);
            text(dc,box(155,y,64,35),fields[i].unit,g_subtitleFont,muted);
            panel(dc,box(225,y+1,172,33),4,paper,
                  g_focusedEditId==fields[i].id?teal:rule);
        }
        drawGraph(dc);
        text(dc,box(432,336,352,26),L"侧键操作",g_uiFont,ink);
        const wchar_t* a[]{L"前进键 + 后退键",L"前进键 + 滚轮",L"后退键 + 滚轮"};
        const wchar_t* b[]{L"切换模式",L"到顶部 / 底部",L"横向滚动"};
        for(int i=0;i<3;++i) {
            int y=365+24*i; line(dc,432,y-1,784,y-1,rule);
            text(dc,box(432,y,182,24),a[i],g_subtitleFont,muted);
            text(dc,box(618,y,166,24),b[i],g_subtitleFont,ink,DT_RIGHT);
        }
    } else {
        text(dc,box(32,82,360,36),L"通用设置",g_titleFont,ink);
        text(dc,box(32,156,345,33),L"系统行为",g_headerFont,ink);
        line(dc,32,198,397,198,rule);
        line(dc,32,263,397,263,rule);
        line(dc,32,327,397,327,rule);
        text(dc,box(433,156,350,33),L"排除的应用",g_headerFont,ink);
        text(dc,box(433,191,350,24),L"每行一个进程名",g_subtitleFont,muted);
        panel(dc,box(432,225,352,191),5,paper,g_focusedEditId==IDC_EDIT_BLACKLIST?teal:rule);
    }
    line(dc,0,451,816,451,rule);
    text(dc,box(163,462,215,35),dirty()?L"有未保存的更改":L"设置已同步",g_subtitleFont,dirty()?teal:muted);
}

void CreateSettingsWindow() {
    using namespace studio;
    const DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;
    RECT r=box(0,0,kSettingsWidth,kSettingsHeight),work{};
    AdjustWindowRectEx(&r,style,FALSE,WS_EX_APPWINDOW);
    SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    const int w=r.right-r.left,h=r.bottom-r.top;
    g_settingsWindow=CreateWindowExW(WS_EX_APPWINDOW,kSettingsClass,tr(L"speed roll 设置"),style,
        work.left+(work.right-work.left-w)/2,work.top+(work.bottom-work.top-h)/2,w,h,
        nullptr,nullptr,g_instance,nullptr);
    if(!g_settingsWindow) return;
    CreateSettingsTooltip(g_settingsWindow);
    button(L"滚动调校",IDC_PAGE_TUNE,231,14,92,33);
    button(L"通用设置",IDC_PAGE_GENERAL,329,14,92,33);
    button(ui::english?L"简体中文":L"English",IDC_LANGUAGE,552,14,105,33);
    auto mode=button(L"切换滚动模式",IDC_MODE,674,14,110,33);
    EnableWindow(mode,!g_config.globalDisabled);
    AddTooltip(g_settingsWindow,mode,L"立即切换普通 / 极速模式");
    for(int i=0;i<3;++i) button(profiles[i].name,IDC_PROFILE_SOFT+i,113+i*95,125,89,32);
    for(int i=0;i<5;++i) {
        const int y=178+i*51, sid=IDC_STEP_FIRST+i*2;
        auto label=control(L"STATIC",fields[i].name,labelFirst+i,32,y,103,35,SS_CENTERIMAGE|SS_NOTIFY);
        auto minus=button(L"−",sid,228,y+4,32,27);
        auto edit=control(L"EDIT",L"",fields[i].id,263,y+7,96,22,WS_TABSTOP|ES_CENTER|ES_AUTOHSCROLL);
        SendMessageW(edit,EM_SETLIMITTEXT,32,0);
        auto plus=button(L"+",sid+1,362,y+4,32,27);
        AddTooltip(g_settingsWindow,label,fields[i].tip); AddTooltip(g_settingsWindow,edit,fields[i].tip);
        AddTooltip(g_settingsWindow,minus,L"减小数值"); AddTooltip(g_settingsWindow,plus,L"增大数值");
    }
    control(L"BUTTON",L"Ctrl / Alt 滚动时保持原速",IDC_CHK_ZOOM,32,209,360,42,WS_TABSTOP|BS_AUTOCHECKBOX);
    if(g_packaged) button(L"管理 Windows 启动应用",IDC_CHK_AUTOSTART,32,277,265,34);
    else control(L"BUTTON",L"登录 Windows 时启动",IDC_CHK_AUTOSTART,32,273,360,42,WS_TABSTOP|BS_AUTOCHECKBOX);
    HWND edit=control(L"EDIT",L"",IDC_EDIT_BLACKLIST,441,235,334,172,WS_TABSTOP|WS_VSCROLL|
                     ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN);
    SetWindowSubclass(edit,BlacklistTabSubclass,1,0);
    AddTooltip(g_settingsWindow,edit,L"这些应用保持原生滚动，不启用侧键滚轮动作。");
    button(L"恢复默认值",IDC_BTN_RESET,32,463,109,34);
    button(L"取消",IDC_BTN_CLOSE,564,463,86,34);
    button(L"保存并应用",IDC_BTN_SAVE,659,463,125,34);
    for(int id:{IDC_PAGE_TUNE,IDC_PAGE_GENERAL,IDC_MODE,IDC_LANGUAGE,IDC_BTN_RESET,IDC_BTN_CLOSE,IDC_BTN_SAVE}) visible(id,true);
    RefreshSettingsControls(); SelectSettingsPage(0);
}
