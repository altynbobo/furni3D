// Скрытое окно OCCT заданного размера — для накопления трассировки путей при выгрузке изображения.
#pragma once
#include <Aspect_DisplayConnection.hxx>
#include <Aspect_Window.hxx>

namespace f3d {
Handle(Aspect_Window) createOffscreenWindow(const Handle(Aspect_DisplayConnection)& disp, int width, int height);
}
