# 混合 Windows 系统测试的目标只选完整的 QtTest 方法，锚点消失就停止配置。
set(suite "${renamed}/tests/tst_core.cpp")
upstream_block(scannerReader "${suite}" "ContentScanner::ReadFn reader(" "QByteArray encode(")
upstream_block(scannerData "${suite}" "QByteArray utf16le(" "// A bulk session whose files")
upstream_block(extractData "${suite}" "QByteArray makeZip(" "// A 1 KB MFT file record")
upstream_block(sampleTree "${suite}" "struct SampleTree {" "// The places of Windows' Settings")
upstream_block(favoriteData "${renamed}/tests/tst_favorites.cpp" "Favorite folder(" "} // namespace")

function(portable_cases target source)
    set(file "${renamed}/tests/${source}.cpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}" "${CMAKE_CURRENT_SOURCE_DIR}/TestHeaders.h")
    file(READ "${file}" code)
    set(body "#include \"TestHeaders.h\"\nclass ${target} : public QObject {\n    Q_OBJECT\nprivate slots:\n")
    foreach(method IN LISTS ARGN)
        string(FIND "${code}" "    void ${method}()" start)
        if(start LESS 0)
            message(FATAL_ERROR "Missing ${source}::${method}")
        endif()
        string(SUBSTRING "${code}" ${start} -1 rest)
        string(FIND "${rest}" "\n    }\n" end)
        if(end LESS 0)
            message(FATAL_ERROR "Incomplete ${source}::${method}")
        endif()
        math(EXPR size "${end} + 7")
        string(SUBSTRING "${rest}" 0 ${size} method_code)
        include("${CMAKE_CURRENT_SOURCE_DIR}/TestFixtures.cmake")
        string(APPEND body "${method_code}")
    endforeach()
    string(APPEND body "};\nQTEST_GUILESS_MAIN(${target})\n#include \"${target}.moc\"\n")
    string(REGEX REPLACE "@([A-Za-z0-9_]+)@" "@\\1\\\\u0040" body "${body}") # 免得被当成 CMake 变量
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${target}.cpp" CONTENT "${body}" @ONLY)
    add_executable(${target} "${CMAKE_CURRENT_BINARY_DIR}/${target}.cpp")
    target_include_directories(${target} PRIVATE "${repo}/third_party/miniz")
    target_link_libraries(${target} PRIVATE test_results Qt6::Test miniz)
    if(target MATCHES "network")
        target_compile_definitions(${target} PRIVATE TEST_NETWORK)
        target_link_libraries(${target} PRIVATE linux_network)
    endif()
    if(target MATCHES "extract|detail")
        target_compile_definitions(${target} PRIVATE TEST_EXTRACT)
        target_link_libraries(${target} PRIVATE wsextract)
    endif()
    set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${generated}/bin")
    add_test(NAME ${target} COMMAND ${target})
endfunction()

portable_cases(tst_core_query tst_core wtf8RoundTrip foldAndFind simdFindMatchesScalar glob wordStart parseQuery
    parseQueryFilters nameSearchFiltersAndOrders homophoneQueries matcherRanking contentFileWords contentFolderSpecs
    matcherTermsInFolders quickFilterConditions quickFilterSearch pinyinBasics pinyinFind pinyinSearch
    simdTextPinyinMasksAndFuzzyScore searchAccelPrefixCacheAndMutations hotColdStorageTieringAndWarmSearchAccel)
portable_cases(tst_core_index tst_core bigFolderLookups siblingLists syncWithDisk folderVerifySchedule foldersDueNow lostEventsBackoff
    passOverOrder unreadyVolumeRetryScheduleIsBounded indexAddFindRemoveMove indexChangesForContent indexPaths
    indexStorageBudget indexKeepsWhatASearchReadsApart mappedIndexStorageSurvivesCompactionAndSnapshot
    indexSizesSurviveTreeChanges folderSizesAllAtOnce snapshotSaysWhyItWasNotSaved longReadLetsReadersPastWriters
    snapshotRoundTrip everyLiveEntryReachable snapshotNamesSharedAndOwn folderRecords interning nameStorage compact
    crawlerGateKeepsTheOrder syncDefersRemovals snapshotKeepsShares)
portable_cases(tst_core_search tst_core nameSearchCancellationBeforeWork nameSearchTopK
    nameSearchDenseBoundaryAtMaxMatched nameSearchDenseBoundaryMaxMatchedPlusOne nameSearchDenseOverLimitPaths
    nameSearchTestsNamesFirst nameSearchKindsAndTimes extensionRanking kindsMixed typeCountsOfASearch
    typeCountsFromTheEngine skippedFileTypes everyFileType skippedFileNames emptyFoldersMarked newestFiles
    relativePath exactName catalogShortcutsRespectQuickFilters placeSearch placeKeywordWordStart frequentAppRanking
    learnedHistoryAcrossResultKinds entityPreferenceAcrossChineseAndPinyin oneLetterBringsBackOpenedApp
    historyContainsAndEntityFallback appSearch appAliases historyCounts historyFormats historyRoundTrip historyNormalize
    historyRanking historyFrecency historyTextCap historyForget)
portable_cases(tst_core_content tst_core localContentFolders contentPausedReachesTheIndexer contentIndexerIdleOnly contentIndexKeepsTexts
    collectTextMatchesReadFile contentUtf8 contentTerms regexNeed regexNeedHolds
    contentPatternTyped contentEitherWord contentRegex contentIndexPattern contentRanking contentChunkBoundaries
    contentUtf16 contentGbk contentNoMatch contentFile gramsOfText contentLeftOut contentIndex contentIndexerReadsFiles
    contentIntake contentIndexerUserPause contentIndexerMergeBackoffAndTidyPolicy contentIndexerFollowsFiles
    contentIndexerReadsNewFiles contentCrowdedFolders contentIndexSharesTexts)
portable_cases(tst_core_extract tst_core contentIndexerReadsCopiesOnce contentAutoSearchReadsFreshText extractWriter extractXml extractDocx extractXlsx extractPptx extractDoc
    extractDocVariants extractRtfDoc extractMhtmlDoc extractWordXmlAndUtf16MarkupDoc extractXls extractPpt
    extractPdf extractTextUnderDocumentNames extractRejects extractEpub docTextSerialization docExtractorSandbox)
portable_cases(tst_index_details tst_contentdetails everyOccurrenceAndUnicodeOffsets termsAcrossDifferentLinesRemainValid
    needlesOfAPattern refinementIsIndependentOfContext pageAndSparseSpreadsheetBoundaries partialAndCancellation
    fileDecodingAndReadErrors exportsKeepTextAndEscapeMarkup atomicReportFiles tableProtocolRoundTripAndValidation
    excelDateRecognitionAndFormatting contentIndexLegacyDocUpgrade contentIndexerDocumentDiagnostics)
portable_cases(tst_index_favorites tst_favorites recentChoicesCanOutrankFavorites commandIconsTravelWithFavorites
    invalidCommandIconsFallBackWithoutLosingCommands commandRoundTripAndSearch keyChordsWrittenAndRead
    hidingStartFavoritesKeepsKeywords keywordStartFindsFavoriteAndCommandIsRecent recentCountRespectsVisibilityAndLimit
    fileRoundTrip fileCleansUp fileOfOtherKinds keywords favoriteOfRows webAddresses webRowsKept webRowGivesWayToItsFavorite
    scopes storeChangesAndKeepsThem dropPieRequests sortedByColumns sortKeepsTheOrderOfBefore importCompletes pinsTakenOver
    newerFileLeftAlone listedFirstWithNothingTyped favoriteHotkeyRoundTrip favoriteGroupsRoundTripAndStore favoriteGroupsMergeAndSearch)
portable_cases(tst_queryhistory tst_queryhistory exactQueriesAndPersistence heldFileIsNotEmpty navigationRestoresDraft corruptAndBoundedInput)

portable_cases(tst_core_scope tst_core filterExtensions previewTextHead chosenFolders excludeFolderTarget
    directChild splitTyped excludedFolders fileTypeFolderSearch typedFolderDoesNotTakeSimilarNames
    indexUncRoots remoteNotInContent shareWidthTrial_data shareWidthTrial shareWidthLetsInAsManyAsItsLimit
    shareScanWindow appInstalledNames settingsMatch contentPlanLooksAtChangesOnly)
target_compile_options(tst_core_scope PRIVATE -include "${core}/SettingsMatch.h")
set_tests_properties(tst_core_scope PROPERTIES ENVIRONMENT [[SystemRoot=C:\Windows]])

upstream_block(localTree "${suite}" "bool indexedIn(" "// Rules that leave out every other volume")
upstream_block(localOptions "${suite}" "IndexService::Options walkedOptions(" "// The index service, there but not answering")
upstream_block(localStatus "${suite}" "using FolderState = IndexService" "// A drive letter no disk has here")
portable_cases(tst_index_service tst_core scheduledFolderCheck chosenFolderGone namesDoNotWaitForContentScans
    walkedVolumeBuildsAndUpdatesContentIndex keptFolderInIndexService changesOutsideChosenFolders chosenFoldersChange
    changeWatcherSetTellSwitchesToWrites writeCountMovesWithWriters moveOnlyChange ownDataFolderIsSearchedByName
    ownWritesAreNoReasonToSave)
target_compile_definitions(tst_index_service PRIVATE TEST_WALKED)

# 网络共享：判断、重试、并发和内容读取都是上游的代码，跑上游的测试。
upstream_block(netFixtures "${renamed}/tests/tst_remotecontent.cpp" "// A server on 127.0.0.1 that answers each connection with" "class RemoteContentTest")
upstream_block(smbFixture "${suite}" "// A server on 127.0.0.1 for share::probeAt" "class CoreTest : public QObject")
portable_cases(tst_network_content tst_remotecontent webDavHosts webAddresses webClientStartsBackedOff davRefusalAtWebDavRoot
    canonicalForms webDavUrls webDavServerAnswers webDavAddressesRaced readErrors stampsFromTheListing stampsAfterARead
    planFromTheIndex remoteLimits readTextFiles shareContentSlices readAgainNotTooOften shareContentThreads shareThreadsNudged
    localOffRemoteOn searchFromTheIndex)
portable_cases(tst_network_shares tst_core uncPaths sharePassWidth sharePassDue uncExcludedPath shareProblems shareScanPause
    shareServerRoot sharePassFailedSaysWhy shareRetry shareProbeRace shareReach shareActionSteps shareCheckFiles
    shareOneAtATime shareServerAnswered shareWindowsMemory shareHearsay)
