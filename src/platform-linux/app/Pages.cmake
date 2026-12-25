# Qt 的原生多页控件按可见行异步渲染并提供文字选区。
set(qtPdf "${kde}/lib/x86_64-linux-gnu")
# 系统安装使用发行版的 PDF 组件，私有前缀自带对应 Qt 模块。
if(NOT "$ENV{LINUXSHUN_PACKAGE}" STREQUAL "1")
file(COPY "${qtPdf}/qt6/plugins/imageformats/libqpdf.so" DESTINATION "${generated}/bin/imageformats")
install(FILES "${qtPdf}/qt6/plugins/imageformats/libqpdf.so" DESTINATION bin/imageformats)
file(COPY "${qtPdf}/qt6/qml/QtQuick/Pdf" DESTINATION "${generated}/bin/QtQuick")
install(DIRECTORY "${qtPdf}/qt6/qml/QtQuick/Pdf" DESTINATION bin/QtQuick)
install(FILES "${qtPdf}/libQt6PdfQuick.so.6.10.2" DESTINATION lib/linuxshun RENAME libQt6PdfQuick.so.6)
foreach(package libqt6pdfquick6 qml6-module-qtquick-pdf qt6-image-formats-plugin-pdf)
    install(FILES "${kde}/share/doc/${package}/copyright" DESTINATION "share/licenses/linuxshun/${package}")
endforeach()
target_link_libraries(linuxshun PRIVATE "-Wl,--no-as-needed" "${qtPdf}/libQt6PdfQuick.so.6" "-Wl,--as-needed")
set_target_properties(linuxshun PROPERTIES INSTALL_RPATH "$ORIGIN/../lib/linuxshun")
endif()
target_sources(linuxshun PRIVATE OfficePreview.cpp)
copy_source(qml/PreviewBody.qml)
adapt("import QtQuick\n" "import QtQuick\nimport QtQuick.Pdf as Pdf\n")
adapt("readonly property bool shown: body.preview.kind === FilePreview.Picture"
      "readonly property bool shown: body.preview.kind === FilePreview.Picture && !pages.active")
adapt("    id: body\n" [=[    id: body

    Loader {
        id: pages
        anchors.fill: parent
        active: body.preview.kind === FilePreview.Picture && body.preview.pageSource.toString().length > 0
        // 延后执行时页面可能已随文件切换销毁，经由常驻的 Loader 转发。
        function refit() { if (item) item.fit() }
        sourceComponent: Pdf.PdfMultiPageView {
            id: reader
            objectName: "documentPages"
            document: Pdf.PdfDocument {
                source: body.preview.pageSource
                onPageCountChanged: function() { if (reader.document && reader.document.pageCount > 0) Qt.callLater(pages.refit) }
            }
            function fit() {
                if (width > 32 && document.pageCount)
                    scaleToWidth(width - 20, height)
            }
            function move(action) {
                const last = document.pageCount - 1
                if (last < 0) return
                const page = action === FilePreview.Top ? 0 : action === FilePreview.Bottom ? last
                           : currentPage + (action === FilePreview.PageUp || action === FilePreview.LineUp ? -1 : 1)
                goToPage(Math.max(0, Math.min(last, page)))
            }
            function changeScale(action) {
                if (action === FilePreview.ZoomReset) fit()
                else renderScale = Math.min(6, Math.max(0.1, renderScale * (action === FilePreview.ZoomIn ? 1.2 : 1 / 1.2)))
            }
            onSelectedTextChanged: {
                body.preview.setPickedText(selectedText)
                if (selectedText.length) body.preview.markTextInteracted()
            }
            Component.onCompleted: fit()
            onWidthChanged: fit()
            Connections {
                target: body.preview
                function onScrollRequested(action) { reader.move(action) }
                function onZoomRequested(action) { reader.changeScale(action) }
            }
            Keys.onPressed: event => {
                if (!(event.modifiers & Qt.ControlModifier)) return
                if (event.key === Qt.Key_PageDown) move(FilePreview.PageDown)
                else if (event.key === Qt.Key_PageUp) move(FilePreview.PageUp)
                else if (event.key === Qt.Key_Home) move(FilePreview.Top)
                else if (event.key === Qt.Key_End) move(FilePreview.Bottom)
                else if (event.key === Qt.Key_C && selectedText.length) body.preview.copySelection()
                else if (event.key === Qt.Key_Plus || event.key === Qt.Key_Equal) changeScale(FilePreview.ZoomIn)
                else if (event.key === Qt.Key_Minus) changeScale(FilePreview.ZoomOut)
                else return
                event.accepted = true
            }
        }
    }
]=])
save_qml()
