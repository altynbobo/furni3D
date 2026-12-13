// windows.h подключается первым: заголовки Qt/OCCT могут подключить его раньше
// с урезанным набором (без WS_*, CS_*, DefWindowProc).
#ifdef _WIN32
#include <windows.h>
#endif

#include "OffscreenWindow.h"

#ifdef _WIN32
#include <WNT_WClass.hxx>
#include <WNT_Window.hxx>
#else
#include <Xw_Window.hxx>
#endif

namespace f3d {

Handle(Aspect_Window) createOffscreenWindow(const Handle(Aspect_DisplayConnection)& disp, int width, int height) {
#ifdef _WIN32
    (void)disp;
    static Handle(WNT_WClass) cls = new WNT_WClass("Furni3DOffscreen", (Standard_Address)DefWindowProcW, CS_OWNDC);
    Handle(WNT_Window) wnd = new WNT_Window("Furni3D", cls, WS_POPUP, 0, 0, width, height, Quantity_NOC_BLACK);
#else
    Handle(Xw_Window) wnd = new Xw_Window(disp, "Furni3D", 0, 0, width, height);
#endif
    wnd->SetVirtual(true);
    return wnd;
}

}  // namespace f3d
