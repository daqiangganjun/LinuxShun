#include "ContentPane.h"
#include "FolderSizes.h"
#include "SettingsEditor.h"
#include "Unsupported.h"

namespace ws {
QString FolderSizes::text(const QString&)
{
    unsupported("FolderSizes::text");
    return tr("未知");
}

void ContentPane::printReport()
{
    unsupported("ContentPane::printReport");
    m_reportStatus = tr("Linux 版请先保存报告，再用文档查看器打印。");
    emit reportChanged();
}

} // namespace ws
