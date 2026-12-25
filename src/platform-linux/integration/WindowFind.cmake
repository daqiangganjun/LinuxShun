# 在窗内定位的上游命令和 Linux 弹窗两个入口共用宿主许可。
set(windowSource "${src}/window-find-plugin")
integration_copy("${windowSource}/main.cpp")
port_patch("        const winfind::LastWindow target = m_watch ?" [=[        if (!ws::integration::WindowPermission::enabled()) {
            Item permission("accessibility",
                chinese() ? "窗内定位需要辅助功能权限" : "Window Find needs accessibility access",
                chinese() ? "按 Enter 前往系统整合，允许读取 AT-SPI 控件" : "Press Enter to allow AT-SPI in System Integration");
            permission.icon = kInfoIcon;
            return {std::move(permission)};
        }
        const winfind::LastWindow target = m_watch ?]=])
port_patch([=[        if (id == "search" && m_popup) {]=] [=[        if (id == "accessibility") {
            if (!ws::integration::WindowPermission::showSettings())
                return {winshun::effect::notify(chinese() ? "请启动 LinuxShun，在系统整合中开启辅助功能" :
                    "Start LinuxShun and enable accessibility in System Integration")};
            return {winshun::effect::hide()};
        }
        if (id == "search" && m_popup) {]=])
file(CONFIGURE OUTPUT "${generated}/upstream/window-find-plugin/main.cpp" CONTENT "#include \"WindowPermission.h\"\n${body}" @ONLY)
get_target_property(sources LinuxShunWindowFind SOURCES)
list(FILTER sources EXCLUDE REGEX "(^|/)window-find-plugin/main[.]cpp$")
set_property(TARGET LinuxShunWindowFind PROPERTY SOURCES "${sources}")
target_sources(LinuxShunWindowFind PRIVATE "${generated}/upstream/window-find-plugin/main.cpp")
add_library(window_permission STATIC "${integration}/WindowPermission.h")
target_link_libraries(window_permission PUBLIC Qt6::DBus)
target_link_libraries(window_access PUBLIC window_permission)
target_include_directories(window_access BEFORE PUBLIC "${integration}" "${adapted}/find")
set_source_files_properties("${windowSource}/PopupWindow.cpp" TARGET_DIRECTORY window_access
    PROPERTIES COMPILE_OPTIONS "-include;${integration}/WindowPermission.h")

integration_copy("${port}/plugins/FindPopup.inc")
port_patch("const QString& problem={})" "const QString& problem={},bool blocked=false)")
port_patch("    label(box(l.footerRect)" [=[    if (blocked) hint=lang==Lang::Zh?QStringLiteral("Enter 前往系统整合    Esc 关闭"):
        QStringLiteral("Enter opens System Integration    Esc closes");
    label(box(l.footerRect)]=])
port_patch("paint(p,view,metrics,issue);" "paint(p,view,metrics,issue,blocked);")
port_patch("    PopupSnapshot view;" [=[    using Permission = ws::integration::WindowPermission;
    Permission permission{this};
    bool blocked=false;
    PopupSnapshot view;]=])
port_patch("        preview.setSingleShot(true);" [=[        connect(&permission,&Permission::revoked,this,&Impl::dismiss);
        preview.setSingleShot(true);]=])
port_patch("        if (attempts++==0) scan.prepare(selected);" [=[        if (!Permission::enabled()) return dismiss();
        if (attempts++==0) scan.prepare(selected);]=])
port_patch("        if (view.matches.empty() || !target) return;" [=[        if (blocked) {
            if (Permission::showSettings()) return dismiss();
            issue=zh()?QStringLiteral("请启动 LinuxShun，在系统整合中开启辅助功能"):QStringLiteral("Start LinuxShun and open System Integration");
            panel->update();
            return;
        }
        if (view.matches.empty() || !target) return;
        if (!Permission::enabled()) return dismiss();]=])
port_patch("        view.scanning=true;" [=[        blocked=!Permission::enabled();
        view.scanning=!blocked;
        if (blocked) {
            scan.problem=zh()?QStringLiteral("窗内定位需要读取窗口控件的辅助功能权限")
                             :QStringLiteral("Window Find needs accessibility access");
            refresh(true);
            return;
        }]=])
port_patch("            scan.scan(target?" [=[            if (!Permission::enabled()) return dismiss();
            scan.scan(target?]=])
port_patch("            view.targets=scan.targets;" [=[            if (!Permission::enabled()) return dismiss();
            view.targets=scan.targets;]=])
port_patch("            bool click=ev->type()==QEvent::MouseButtonRelease;" [=[            bool click=ev->type()==QEvent::MouseButtonRelease;
            if (blocked && click && (box(metrics.listAreaRect).contains(pos) || box(metrics.footerRect).contains(pos))) {
                activate();
                return true;
            }]=])
file(CONFIGURE OUTPUT "${adapted}/find/FindPopup.inc" CONTENT "${body}" @ONLY)
