# 只改构建目录里的系统调用和临时目录写法。上游夹具变更时必须复核。
function(fixture before after)
    string(FIND "${method_code}" "${before}" at)
    if(at LESS 0)
        message(FATAL_ERROR "Review ${method} fixture: ${before}")
    endif()
    string(REPLACE "${before}" "${after}" method_code "${method_code}")
    set(method_code "${method_code}" PARENT_SCOPE)
endfunction()

if(method STREQUAL "everyLiveEntryReachable")
    # FileIndex::compact 的前置条件是已停止名称驻留。
    fixture([[index->compact(pick(2) == 0);]] [[index->setInterning(false);
                    index->compact(pick(2) == 0);]])
elseif(method STREQUAL "syncWithDisk")
    fixture([[rootPath + L"\\skip"]] [[rootPath + L"/skip"]])
elseif(method STREQUAL "syncDefersRemovals")
    fixture([[dir.path.ends_with(L"\\locked")]] [[dir.path.ends_with(L"/locked")]])
elseif(method STREQUAL "contentIntake")
    fixture([[root + u"\\a.txt"]] [[root + u"/a.txt"]])
    fixture([[root + u"\\project"]] [[root + u"/project"]])
    fixture([[root + u"\\project2\\a.txt"]] [[root + u"/project2/a.txt"]])
elseif(method STREQUAL "contentIndexerIdleOnly")
    fixture([[::SetEnvironmentVariableW(L"LINUXSHUN_USER", who);]]
        [[if (who) qputenv("LINUXSHUN_USER", QString::fromWCharArray(who).toUtf8()); else qunsetenv("LINUXSHUN_USER");]])
elseif(method STREQUAL "contentAutoSearchReadsFreshText")
    fixture([[folder = index->addRoot(top.left(2).toStdString());
            for (const QString& name : top.mid(3).split(u'\\', Qt::SkipEmptyParts))
                folder = index->add(folder, name.toStdString(), EntryFlag::Directory);]]
        [[folder = index->addRoot(top.toStdString());]])
elseif(method STREQUAL "localContentFolders")
    fixture([[parent = index->addRoot(top.left(2).toStdString());
            for (const QString& name : top.mid(3).split(u'\\', Qt::SkipEmptyParts))
                parent = index->add(parent, wtf8::fromUtf16(wtf8::view(name)), EntryFlag::Directory);]]
        [[parent = index->addRoot(top.toStdString());]])
    fixture([[top.left(2).toStdString()]] [[top.toStdString()]])
    fixture([[top + u"\\project"]] [[top + u"/project"]])
    fixture([[scoped + u"\\nested\\notes.txt"]] [[scoped + u"/nested/notes.txt"]])
    fixture([[top + u"\\project2\\notes.txt"]] [[top + u"/project2/notes.txt"]])
    # 测试先按路径排序，斜线排在数字前，反斜线在数字后。
    fixture([[QStringList{outside, inside}]] [[QStringList{inside, outside}]])
elseif(method STREQUAL "contentIndexKeepsTexts")
    fixture([[QVERIFY(::CopyFileExW(from.c_str(), to.c_str(), nullptr, nullptr, nullptr, 0));]]
        [[QVERIFY(QFile::copy(f.absoluteFilePath(), QString::fromStdWString(to)));
            posix::Fd copy(posix::openRegular(posix::native(to)));
            QVERIFY(posix::claim(copy.fd));]])
endif()

if(method_code MATCHES "QSignalSpy spy")
    fixture([[QSignalSpy spy(&engine, &SearchEngine::resultsReady);]] [[QueuedResults queuedResults(engine);
        QSignalSpy spy(&queuedResults, &QueuedResults::ready);]])
endif()

if(method STREQUAL "contentPlanLooksAtChangesOnly")
    fixture([[wchar_t oldProfile[MAX_PATH] {};
        const bool hadProfile = ::GetEnvironmentVariableW(L"USERPROFILE", oldProfile, MAX_PATH) > 0;
        ::SetEnvironmentVariableW(L"USERPROFILE", L"C:\\home");
        const auto restoreProfile
            = qScopeGuard([&] { ::SetEnvironmentVariableW(L"USERPROFILE", hadProfile ? oldProfile : nullptr); });]]
        [[const auto old = qgetenv("HOME");
        QVERIFY(QDir(tmp.path()).mkdir(u"home"_s));
        qputenv("HOME", tmp.filePath(u"home"_s).toUtf8());
        const auto restoreProfile = qScopeGuard([&] { qputenv("HOME", old); });]])
    fixture([["C:", false]] [[tmp.path().toStdString(), false]])
    fixture([[index->addRoot("C:")]] [[index->addRoot(tmp.path().toStdString())]])
endif()

if(method STREQUAL "searchFromTheIndex")
    fixture([[sharePath + u"\\a.txt"_s]] [[sharePath + u"/a.txt"_s]])
endif()

if(target STREQUAL "tst_index_service")
    string(REPLACE [[\\]] "/" method_code "${method_code}")
    if(method STREQUAL "chosenFolderGone")
        # Linux 的一个显式根对应一个遍历卷。
        fixture("service.suspendVolume(drive);" "service.suspendVolume(docs); service.suspendVolume(pics);")
        fixture("service.resumeVolume(drive);" "service.resumeVolume(docs); service.resumeVolume(pics);")
    elseif(method STREQUAL "walkedVolumeBuildsAndUpdatesContentIndex")
        fixture([[::MoveFileExW(reinterpret_cast<LPCWSTR>(tmpPath.utf16()), reinterpret_cast<LPCWSTR>(betaPath.utf16()),
            MOVEFILE_REPLACE_EXISTING)]] [[::rename(QFile::encodeName(tmpPath), QFile::encodeName(betaPath)) == 0]])
    elseif(method STREQUAL "moveOnlyChange")
        fixture([[EntryId e = index.addRoot(QString::fromStdWString(t.substr(0, 2)).toStdString());
            for (const QString& part : QString::fromStdWString(t.substr(3)).split(u'/'))
                e = index.add(e, part.toStdString(), EntryFlag::Directory);]]
            [[index.addRoot(QString::fromStdWString(t).toStdString());]])
    endif()
endif()
