#pragma once

class QWindow;

namespace Controls {
void initializePopupGlass();
bool applyPopupGlass(QWindow *window, double radius);
}
