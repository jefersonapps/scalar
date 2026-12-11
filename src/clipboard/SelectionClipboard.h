#pragma once
#include "documents/Document.h"
#include <QImage>
#include <memory>

namespace scalar {
// The clipboard owns this snapshot independently of the source board/canvas.
bool setSelectionClipboard(Project project, QImage fragment = {});
std::shared_ptr<const Project> selectionClipboardProject();
}
