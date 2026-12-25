# 保持索引分支文件可独立合并，精确锚定三处 Linux 平台边界。
function(port_patch before after)
    string(FIND "${body}" "${before}" at)
    if(at LESS 0)
        message(FATAL_ERROR "Review Linux index boundary in ${path}: ${before}")
    endif()
    string(REPLACE "${before}" "${after}" result "${body}")
    set(body "${result}" PARENT_SCOPE)
endfunction()

set(path "${port}/core/index/Initialize.inc")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
file(READ "${path}" body)
string(FIND "${body}" "    m_folder = folder.isEmpty()" begin)
string(FIND "${body}" "    localOptions(m_options, m_folder);" end)
if(begin LESS 0 OR end LESS_EQUAL begin)
    message(FATAL_ERROR "Review asynchronous storage initialization")
endif()
math(EXPR length "${end} - ${begin}")
string(SUBSTRING "${body}" ${begin} ${length} storage)
port_patch("${storage}" "    if (!m_options.deferStorage) openLinuxStorage(folder);\n")
port_patch([=[#include "index/shared/Initialize_Constructor.inc"]=] [=[#include "app/IndexStart.inc"
#include "index/shared/Initialize_Constructor.inc"]=])
string(APPEND body [=[
    if (m_options.deferStorage) {
        for (auto* timer : {&m_saveTimer, &m_resyncTimer, &m_volumesTimer, &m_unreadyTimer, &m_folderResyncTimer, &m_verifyTimer})
            timer->setParent(this);
    }
]=])
file(CONFIGURE OUTPUT "${generated}/IndexInit.inc" CONTENT "${body}" @ONLY)
file(CONFIGURE OUTPUT "${generated}/IndexStorage.inc" CONTENT "${storage}" @ONLY)

# IndexService.cpp 已接近仓库行数上限。保留完整上游保存段，只补失败分支和结果发布。
set(path "${generated}/index/shared/Save_WriteSnapshot.inc")
file(READ "${path}" body)
port_patch([=[        if (!writeScopeFile(path, scope))
            qWarning("LinuxShun: cannot save the chosen folders' state beside %ls", qUtf16Printable(QDir::toNativeSeparators(path)));
        return Save::Written;]=] [=[        if (!writeScopeFile(path, scope)) {
            m_dirty = true;
            m_storageFailed.store(true);
            qWarning("Index scope write failed (errno %d)", errno);
            return Save::Failed;
        }
        m_lastSavedMs.store(QDateTime::currentMSecsSinceEpoch());
        m_storageFailed.store(false);
        return Save::Written;]=])
port_patch([=[    qWarning("LinuxShun: cannot save the index to %ls: %ls", qUtf16Printable(QDir::toNativeSeparators(path)), qUtf16Printable(whyNot));]=]
           [=[    m_storageFailed.store(true);
    qWarning("Index snapshot write failed (errno %d)", errno);]=])
file(CONFIGURE OUTPUT "${path}" CONTENT "${body}" @ONLY)

foreach(unit IN ITEMS Scan ChangeWatcher)
    set(path "${port}/core/${unit}.cpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" body)
    if(unit STREQUAL "Scan")
        port_patch("    if (input.isEmpty()) {" "    if (input.isEmpty() && !ws::deferMountRead) {")
        port_patch("            if (!tree->allowed(child, join(disk, name))) {"
            "            const auto physical = join(disk, name);
            if (crawler.blocksMount(child) || crawler.blocksMount(physical)) {
                if (std::ranges::any_of(tree->mounts.load()->mounts, [&](const auto& mount){return mount.path == physical;}))
                    if (auto watcher = tree->watcher.load().lock()) watcher->skip(child);
                continue;
            }
            if (!tree->allowed(child, physical)) {")
        port_patch("#include \"Scan.h\"" "#include \"Scan.h\"\n#include \"WatchLimits.h\"")
    else()
        port_patch("#include \"ChangeWatcher.h\"" "#include \"ChangeWatcher.h\"\n#include \"WatchLimits.h\"")
        port_patch("        gap.error = error;" "        if (error == ENOSPC && gap.error == ENOSPC) return;\n        gap.error = error;")
        port_patch("    for (const auto& [root, errors] : failures) {" "    for (const auto& [root, errors] : failures) {
        if (errors.contains(ENOSPC)) watchLimits::set(this, true);")
        port_patch("ChangeWatcher::~ChangeWatcher() { shutdown(); }" "ChangeWatcher::~ChangeWatcher() { shutdown(); watchLimits::set(this, false); }")
    endif()
    set_source_files_properties("${path}" DIRECTORY "${port}/core" PROPERTIES HEADER_FILE_ONLY TRUE)
    file(CONFIGURE OUTPUT "${generated}/${unit}.cpp" CONTENT "${body}" @ONLY)
    target_sources(wscore PRIVATE "${generated}/${unit}.cpp")
endforeach()
target_include_directories(wscore PRIVATE "${port}")
