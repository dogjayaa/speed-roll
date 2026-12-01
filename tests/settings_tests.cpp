// Render the real native controls without starting the tray, mouse hook or input worker.
#include "../main.cpp"
#include <cassert>

static void snapshot(const char* path) {
    RECT r{}; GetClientRect(g_settingsWindow,&r);
    HDC screen=GetDC(nullptr),dc=CreateCompatibleDC(screen);
    BITMAPINFO info{}; auto& h=info.bmiHeader;
    h.biSize=sizeof(h); h.biWidth=r.right; h.biHeight=r.bottom;
    h.biPlanes=1; h.biBitCount=32; h.biCompression=BI_RGB;
    void* pixels=nullptr;
    HBITMAP bmp=CreateDIBSection(screen,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
    assert(bmp && pixels); auto old=SelectObject(dc,bmp);
    RedrawWindow(g_settingsWindow,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    SendMessageW(g_settingsWindow,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);
    for(HWND child=GetWindow(g_settingsWindow,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)) {
        if(!(GetWindowLongPtrW(child,GWL_STYLE)&WS_VISIBLE)) continue;
        RECT b{}; GetWindowRect(child,&b); MapWindowPoints(nullptr,g_settingsWindow,reinterpret_cast<POINT*>(&b),2);
        assert(b.left>=0 && b.top>=0 && b.right<=r.right && b.bottom<=r.bottom);
        HDC childDc=CreateCompatibleDC(screen);
        HBITMAP image=CreateCompatibleBitmap(screen,b.right-b.left,b.bottom-b.top);
        auto previous=SelectObject(childDc,image);
        RECT local{0,0,b.right-b.left,b.bottom-b.top};
        FillRect(childDc,&local,static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        SendMessageW(child,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(childDc),PRF_CLIENT|PRF_ERASEBKGND);
        BitBlt(dc,b.left,b.top,local.right,local.bottom,childDc,0,0,SRCCOPY);
        SelectObject(childDc,previous); DeleteObject(image); DeleteDC(childDc);
    }
    GdiFlush();
    DWORD n=r.right*r.bottom*4;
    BITMAPFILEHEADER file{0x4d42,static_cast<DWORD>(14+sizeof(h)+n),0,0,14+sizeof(h)};
    FILE* out=std::fopen(path,"wb"); assert(out); std::fwrite(&file,14,1,out);
    std::fwrite(&h,sizeof(h),1,out); std::fwrite(pixels,n,1,out); std::fclose(out);
    SelectObject(dc,old); DeleteObject(bmp); DeleteDC(dc); ReleaseDC(nullptr,screen);
}

int main(int argc,char** argv) {
    assert(argc==4||argc==5); SetProcessDPIAware(); g_instance=GetModuleHandleW(nullptr);
    wchar_t temp[MAX_PATH]{}, ini[MAX_PATH]{};
    assert(GetTempPathW(MAX_PATH,temp) && GetTempFileNameW(temp,L"srl",0,ini));
    g_configPath=ini;
    const bool startEnglish=argc==5 && std::strcmp(argv[4],"en")==0;
    ui::english=startEnglish;
    INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_WIN95_CLASSES}; InitCommonControlsEx(&cc);
    CreateFonts(std::atoi(argv[1])); assert(RegisterWindowClasses()); CreateSettingsWindow();
    SetWindowPos(g_settingsWindow,nullptr,-16000,-16000,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    ShowWindow(g_settingsWindow,SW_SHOWNOACTIVATE);
    assert(g_settingsWindow && studio::matches(studio::profiles[1]) && !studio::dirty());
    snapshot(argv[2]);
    auto click=[](int id){SendDlgItemMessageW(g_settingsWindow,id,BM_CLICK,0,0);};
    click(IDC_PROFILE_FAST); assert(studio::matches(studio::profiles[2])&&studio::dirty());
    click(IDC_STEP_FIRST+5); assert(GetControlText(g_settingsWindow,IDC_EDIT_MAX)==L"12.5");
    click(IDC_PAGE_GENERAL); assert(g_settingsPage==1);
    assert(!(GetWindowLongPtrW(GetDlgItem(g_settingsWindow,IDC_EDIT_FAST),GWL_STYLE)&WS_VISIBLE));
    SetControlText(g_settingsWindow,IDC_EDIT_BLACKLIST,L"example.exe");
    click(IDC_LANGUAGE);
    assert(ui::english!=startEnglish);
    assert(GetControlText(g_settingsWindow,IDC_BTN_SAVE)==(ui::english?L"Save and apply":L"保存并应用"));
    assert(GetControlText(g_settingsWindow,IDC_EDIT_MAX)==L"12.5" && g_settingsPage==1);
    ui::english=startEnglish; LoadConfig(); assert(ui::english!=startEnglish);
    click(IDC_LANGUAGE);
    click(IDC_PAGE_TUNE); click(IDC_PAGE_GENERAL);
    assert(GetControlText(g_settingsWindow,IDC_EDIT_BLACKLIST)==L"example.exe");
    click(IDC_BTN_RESET); assert(!studio::dirty());
    snapshot(argv[3]); DestroyWindow(g_settingsWindow);
    g_packaged=true; CreateSettingsWindow();
    assert(GetControlText(g_settingsWindow,IDC_CHK_AUTOSTART)==tr(L"管理 Windows 启动应用"));
    assert((GetWindowLongPtrW(GetDlgItem(g_settingsWindow,IDC_CHK_AUTOSTART),GWL_STYLE)&BS_TYPEMASK)==BS_OWNERDRAW);
    assert(!QueryAutoStart() && SetAutoStart(true));
    DestroyWindow(g_settingsWindow); DeleteFonts();
    assert(DeleteFileW(ini));
    std::puts("PASS: layout, profiles, edits, language switching/persistence, Store startup UI, native snapshots");
}
