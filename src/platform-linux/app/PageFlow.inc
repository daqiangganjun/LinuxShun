if (mode=="pages") {
    const auto dir=work+u"/owned/"_s;
    std::vector<std::vector<std::string>> pages;
    for(int i=1;i<=401;++i) pages.push_back({"Visible page "+std::to_string(i),"LinuxShun selection"});
    const auto path=dir+u"long.pdf"_s;
    QFile pdf(path);
    VERIFY(pdf.open(QIODevice::NewOnly|QIODevice::WriteOnly) && pdf.write(makePdf(pages))>0);
    pdf.close();
    VERIFY(until(visible));
    auto* preview=app.m_preview.get();
    preview->show({path,u"long.pdf"_s});
    auto view=[&]()->QQuickItem* {
        if (!preview->window()) return nullptr;
        auto find=[&](auto&& self,QQuickItem* parent)->QQuickItem*{
            if (parent->objectName()==u"documentPages") return parent;
            for (auto* child : parent->childItems()) if (auto* found=self(self,child)) return found;
            return nullptr;
        };
        return find(find,preview->window()->contentItem());
    };
    auto ready=[&]{return view() && view()->property("currentPageRenderingStatus").toInt()==1;};
    VERIFY(until(ready,6500));
    auto shot=[&](const QString& name){waitMs(250);return preview->window()->grabWindow().save(work+u"/"_s+name+u".png"_s);};
    VERIFY(shot(u"pages-first"_s));
    auto jump=[&](int code,int page) {
        key(w,code,Qt::ControlModifier);
        const auto ok=until([&]{return ready() && view()->property("currentPage").toInt()==page;});
        if (!ok && view()) qWarning()<<"Page mismatch"<<page<<view()->property("currentPage")<<view()->property("currentPageRenderingStatus");
        return ok;
    };
    VERIFY(jump(Qt::Key_PageDown,1));
    VERIFY(jump(Qt::Key_PageUp,0));
    QElapsedTimer timer;
    timer.start();
    VERIFY(jump(Qt::Key_End,400));
    qInfo()<<"Jump to page 401 (ms)"<<timer.elapsed();
    VERIFY(shot(u"pages-end"_s) && jump(Qt::Key_Home,0));
    const auto scale=view()->property("renderScale").toDouble();
    VERIFY(preview->zoom(FilePreview::ZoomIn) && until([&]{return view()->property("renderScale").toDouble()>scale;}));
    waitMs(220);
    VERIFY(QMetaObject::invokeMethod(view(),"selectAll"));
    VERIFY(until([&]{return preview->selectedText().contains(u"LinuxShun selection");}));
    preview->copySelection();
    VERIFY(qApp->clipboard()->text().contains(u"LinuxShun selection"));
    VERIFY(shot(u"pages-selected"_s));
    preview->close();
    if (qEnvironmentVariableIsSet("LINUXSHUN_TEST_OFFICE") || QFileInfo::exists(u"/usr/lib/libreoffice/program/soffice.bin"_s)) {
        QFile doc(dir+u"pages.docx"_s);
        const auto bytes=makeZip({{"[Content_Types].xml",R"(<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Override PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/></Types>)"},
            {"_rels/.rels",R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="word/document.xml"/></Relationships>)"},
            {"word/document.xml",R"(<w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main"><w:body><w:p><w:r><w:t>Original office layout</w:t><w:br w:type="page"/><w:t>Second page</w:t></w:r></w:p></w:body></w:document>)"}});
        VERIFY(doc.open(QIODevice::NewOnly|QIODevice::WriteOnly) && doc.write(bytes)>0);
        doc.close();
        preview->show({doc.fileName(),u"pages.docx"_s});
        VERIFY(until(ready,18000));
        const auto rendered=preview->source();
        const auto version=QFileInfo(rendered).lastModified();
        VERIFY(rendered.endsWith(u".pdf") && jump(Qt::Key_PageDown,1) && shot(u"office-page"_s));
        preview->close();
        preview->show({doc.fileName(),u"pages.docx"_s});
        VERIFY(until(ready) && preview->source()==rendered && QFileInfo(rendered).lastModified()==version);
    }
    return true;
}
