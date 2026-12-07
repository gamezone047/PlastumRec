#define wWinMain recorderEntry
#include "../src/main.cpp"
#undef wWinMain
#include <iostream>
void preview(HWND h,const wchar_t* path) {
    HDC screen=GetDC(h),memory=CreateCompatibleDC(screen);
    HBITMAP bitmap=CreateCompatibleBitmap(screen,uiWidth,uiHeight); auto old=SelectObject(memory,bitmap);
    SendMessageW(h,WM_PRINT,(WPARAM)memory,PRF_CLIENT|PRF_CHILDREN|PRF_ERASEBKGND);
    SelectObject(memory,old);
    Gdiplus::Bitmap rendered(bitmap,nullptr);
    UINT count=0,size=0; Gdiplus::GetImageEncodersSize(&count,&size); std::vector<BYTE> bytes(size);
    auto codecs=reinterpret_cast<Gdiplus::ImageCodecInfo*>(bytes.data()); Gdiplus::GetImageEncoders(count,size,codecs);
    bool saved=false; for(UINT i=0;i<count;++i) if(wcscmp(codecs[i].MimeType,L"image/png")==0) saved=rendered.Save(path,&codecs[i].Clsid)==Gdiplus::Ok;
    DeleteObject(bitmap); DeleteDC(memory); ReleaseDC(h,screen); if(!saved) throw std::runtime_error("UI preview save failed");
}
int wmain() {
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED); SetProcessDPIAware();
    Gdiplus::GdiplusStartupInput input; Gdiplus::GdiplusStartup(&graphicsToken,&input,nullptr);
    loadBrandImage(201,bannerStream,headerBanner); loadBrandImage(203,logoStream,brandLogo);
    INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_WIN95_CLASSES}; InitCommonControlsEx(&cc);
    settings.folder=L"G:\\Recordings\\PlastumRec";
    WNDCLASSW cls{}; cls.hInstance=GetModuleHandleW(nullptr); cls.lpfnWndProc=wndProc; cls.lpszClassName=L"PlastumRecPreview"; cls.hbrBackground=darkBackground; RegisterClassW(&cls);
    auto h=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,cls.lpszClassName,L"UI preview",WS_POPUP,0,0,uiWidth,uiHeight,nullptr,nullptr,cls.hInstance,nullptr);
    try {
        preview(h,L"G:\\Codex\\Temp\\plastumrec-v201-record.png");
        SendMessageW(h,WM_UPDATE,0,(LPARAM)new Update{L"Replay armed - press Start",false,true,false,false});
        preview(h,L"G:\\Codex\\Temp\\plastumrec-v201-replay.png");
        DestroyWindow(h); std::cout<<"UI previews rendered\n"; return 0;
    } catch(const std::exception& e) {std::cerr<<e.what(); return 1;}
}
