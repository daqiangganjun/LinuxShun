if (mode == "bare") {
    // 底线：没有任何桌面后端时也能启动、呼出、搜索、打开设置页、退出。
    VERIFY(until([&]{ return hidden() && w->property("prewarmed").toBool(); },10000));
    for (const auto& value : desktop::report()) VERIFY(value.toObject().value(u"backend"_s).toString() == u"none"_s);
    VERIFY(second({u"--toggle"_s}) && until(visible));
    launcher->setQuery(u"bare-target"_s);
    const auto* rows = launcher->results();
    VERIFY(until([&]{ return rows->count()>0
        && rows->data(rows->index(0),rows->roleNames().key("path")).toString().endsWith(u"/owned/bare-target.txt"_s); },10000));
    waitMs(400); // 刚出现时的再次呼出按连按忽略
    VERIFY(second({u"--toggle"_s}) && until(hidden));
    // 缺运行权限的程序：先问；取消不动权限，同意后只给属主加运行权限并启动。
    const auto program = work + u"/owned/true"_s; // 名字不能改：多合一的 coreutils 按它分派
    VERIFY(QFile::copy(u"/usr/bin/true"_s, program) && QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner));
    const auto asked = [] {
        for (auto* widget : QApplication::topLevelWidgets())
            if (auto* box = qobject_cast<QMessageBox*>(widget); box && box->isVisible()) return box;
        return static_cast<QMessageBox*>(nullptr);
    };
    const auto answer = [&](QMessageBox::ButtonRole role) {
        shell::open(program);
        if (!until([&]{ return asked() != nullptr; })) return false;
        auto* box = asked();
        if (static_cast<QAbstractButton*>(box->defaultButton()) != box->escapeButton()) return false; // 回车不能等于同意
        for (auto* button : box->buttons())
            if (box->buttonRole(button) == role) button->click();
        return until([&]{ return asked() == nullptr; });
    };
    const auto runs = [&] { return QFile::permissions(program) & (QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther); };
    VERIFY(answer(QMessageBox::RejectRole) && !runs());
    VERIFY(answer(QMessageBox::AcceptRole) && until([&]{ return runs() == QFile::ExeOwner; }));
    app.showSettings();
    auto* settings = app.m_settingsWindow.data();
    VERIFY(settings && until([&]{ return settings->isVisible(); }));
    VERIFY(QMetaObject::invokeMethod(settings, "loadAllPages"));
    for (int i = 0; i < 13; ++i) {
        VERIFY(QMetaObject::invokeMethod(settings, "showPage", Q_ARG(QVariant, i), Q_ARG(QVariant, 0)));
        waitMs(55);
        VERIFY(settings->property("currentPage").toInt() == i);
    }
    // 被拦的行里，开关一律为关、不可点，分段选择没有选中项，并且说得出原因。
    int blocked = 0, kept = 0;
    bool honest = true;
    const std::function<void(QQuickItem*, bool)> walk = [&](QQuickItem* item, bool off) {
        const bool row = item->property("linuxReason").isValid();
        if (row && item->property("linuxOff").toBool()) {
            ++blocked;
            // 整张卡片用不了时原因写在卡片上；只针对 Windows 软件的行不显示。
            const auto shown = item->property("shown");
            if (!off && (!shown.isValid() || shown.toBool()) && item->property("linuxReason").toString().isEmpty()) {
                qWarning().noquote() << "Blocked setting without a reason:" << item->property("title").toString();
                honest = false;
            }
            off = true;
        } else if (off && item->property("shownChecked").isValid()) {
            kept += item->property("checked").toBool(); // 保存的值原样留着
            honest = honest && !item->property("shownChecked").toBool() && !item->isEnabled();
        } else if (off && item->property("currentTab").isValid()) {
            honest = honest && item->property("currentTab").toInt() == -1 && !item->isEnabled();
        }
        for (auto* child : item->childItems()) walk(child, off);
    };
    walk(settings->contentItem(), false);
    VERIFY(blocked > 0 && kept > 0 && honest);
    settings->hide();
    return true;
}
