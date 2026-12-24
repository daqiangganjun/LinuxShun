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

void ContentPane::load()
{
    unsupported("ContentPane::load");
    m_busy = false;
    m_message = tr("Linux 版暂不支持文档提取");
    emit changed();
}
void ContentPane::copyText(bool)
{
    unsupported("ContentPane::copyText");
    flashCopyFeedback(tr("Linux 版暂不支持复制文档内容"));
}
void ContentPane::copyTableCell(int, int, bool) { copyText(false); }
void ContentPane::copyTableRow(int, bool, bool) { copyText(false); }
void ContentPane::copyTableColumn(int, bool) { copyText(false); }
void ContentPane::prepareReport(bool, bool, bool, bool, bool)
{
    unsupported("ContentPane::prepareReport");
    m_reporting = false;
    m_reportStatus = tr("Linux 版暂不支持生成或导出报告");
    emit reportChanged();
}
void ContentPane::copyReport() { prepareReport(false, false, false, false, false); }
void ContentPane::saveReport(int) { copyReport(); }
void ContentPane::printReport() { copyReport(); }

void SettingsEditor::copyMcpSnippet(const QString&)
{
    unsupported("SettingsEditor::copyMcpSnippet");
    setMcpMessage(tr("Linux 版暂不支持复制 MCP 配置"));
}
} // namespace ws
