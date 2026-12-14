#pragma once
#include <QString>
#include <atomic>

namespace scalar {
QString constructionEncoder();
QString installConstructionEncoder(std::atomic<int>& progress,const std::atomic<bool>& cancelled);
}
