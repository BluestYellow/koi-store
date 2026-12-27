#pragma once

#include <QWidget>
#include <functional>

namespace Chrome {
bool supported(bool preview);
void addSidebarDivider(QWidget *rail, std::function<void(int)> finished);
void addResizeGrips(QWidget *root);
QWidget *controls(bool dark, bool colored);
QWidget *titleRegion(bool integrated);
}
