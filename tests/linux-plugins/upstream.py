#!/usr/bin/env python3
"""从上游的插件测试生成 Linux 版。只去掉下面列出的 Windows 用例，名字对不上就停止配置。"""
import re
import sys
from pathlib import Path

# 用例 -> 不在 Linux 上跑的原因。
SKIP = {
    'tst_plugin': {
        'Windows 令牌、作业、权限表与提权': '''elevatedPluginsFollowTheHost elevatedPluginWithoutElevatedHost
            bundledElevatedPluginRunsFromItsFolder screenshotTranslationWithElevatedHost jobsAndPermissions
            jobLimitsUnelevatedToo onlyTokenIsAdministrators uiRestrictionsLeaveTheClipboardReadable
            clipboardReaderReadsAnotherProgramsFiles uiPluginKeepsInputMethodExtensions labelLowWithoutWriteOwner
            refusedStartSaysWhy refusedStartMessagesAndReload captureManifestAllowsRecordingWorker''',
        '独立的 runner 进程，Linux 由宿主直接拉起沙箱': '''runnerCrashReleasesHotkeysAndWork runnerCrashRecovers
            settingsRequestRecovers settingsRequestRecovers_data builtInToolsRunInsideTheRunner protocolQuery''',
        '共享 Qt 只有 Windows 有': 'sharedQtManifest sharedQtStartsWithoutBundledRuntime sharedQtRejectsBeforeStarting',
        '官方标识只属于随包插件，用户目录里的一律不认': 'optionalWebProvider translators',
        '注册表、py.exe、uv 转接程序和 Windows 代码页': '''pythonUvTrampolines pythonVenvs pythonInstallManager pythonRefusals
            pythonRegistry pythonLaunchFor pythonVenvThroughTheRunner encodingOem stderrAnsi onceArgvAndEnvironment''',
        '已知文件夹接口与盘符路径': '''zeroCodeRuns zeroCodeKnownFolders zeroCodeSuggest zeroCodeRedirectedStartup
            detailsPlainFilePath detailsPlainFilePath_data detailsFileInFolder detailsRowFile detailsItemAndRow detailsRoundTrip
            contentProviderRowsNarrowedToKinds mergeContentDedupNormalizesSeparators''',
        'Windows 的电源、选区与 Scintilla 接口': '''powerActionNames hibernatedLaptopIsNotWoken powerExecuteLauncher
            powerToolRequiresSystemPower selectedTextRequiresSelectionRead scintillaSelectionIsRead selectedTextCopyFallbackPolicy''',
        '文件被占用时改不了名字，Linux 没有这回事': 'removeIsAllOrNothing prepareStaged',
        '凭据管理器，Linux 用 KWallet，由 desktop_data 覆盖': '''uninstallRemovesEverything settingsAPluginMaySetItself
            hiddenSettingIsKeptToldAndUpdated rangedSettingsAreKeptInRange secretsStayOutOfTheIni''',
        '中继与 CNB 镜像，Linux 只连 GitHub': 'fetchSignedFallsBackToOrigin fetchSignedFallsBackToCnbPair fetchSignedSkipsDeadHostsForSignature',
    },
    'tst_pluginupdates': {'窗口枚举': 'aShownWindowIsSomethingOpen'},
    'tst_plugincommands': {},
    'tst_pluginreadme': {'Windows 代码页': 'ansiReadmeIsNotMojibake'},
    'tst_pluginui': {'Windows 的分层窗口': 'maximizedIsDrawnByTheProcessorToo'},
}
# 写法只差在平台上的断言。
EDIT = {
    'tst_plugin': [('QDir().rmdir(userDir + u"/test.linked"_s)', 'QFile::remove(userDir + u"/test.linked"_s)'),
                   ('placed.endsWith(u"\\\\test.inst"_s)', 'placed.endsWith(u"/test.inst"_s)'),
                   # 以 / 开头的地址并到列表自己的域名下，仍是 https。
                   ('QCOMPARE(web->items.size(), 1u);', 'QCOMPARE(web->items.size(), 2u);'),
                   ('QCOMPARE(web->skipped, 2);', 'QCOMPARE(web->skipped, 1);'),
                   # 等待时每 10 毫秒取一次，Linux 的管道一次最多 64 KB，16 MB 要好几秒。
                   ('spec.runtimeExtra = {{u"debounceMs"_s, 0}, {u"timeoutMs"_s, 5000}};\n        QVERIFY(!f.install(spec).isEmpty());\n'
                    '        QVERIFY(f.host->query(u"fk x"_s, Scope::All, 1));\n        QVERIFY2(f.waitFailure(1), qPrintable',
                    'spec.runtimeExtra = {{u"debounceMs"_s, 0}, {u"timeoutMs"_s, 20000}};\n        QVERIFY(!f.install(spec).isEmpty());\n'
                    '        QVERIFY(f.host->query(u"fk x"_s, Scope::All, 1));\n        QVERIFY2(f.waitFailure(1, 22000), qPrintable'),
                   # Linux 上随包插件同意过一次后，多要接口也要重新确认；从没问过的仍照常运行。
                   ('bundledDir + u"/test.came/plugin.json"_s, manifestOf(u"test.came"_s, u"1.0.0"_s, u"cm"_s, {u"processes"_s})',
                    'bundledDir + u"/test.came/plugin.json"_s, manifestOf(u"test.came"_s, u"1.0.0"_s, u"cm"_s, {})'),
                   # 没有单独的 runner 程序。
                   ('QTest::newRow("runner-not-found") << u"runner"_s;', '')],
    'tst_plugincommands': [('QCOMPARE(state(f.run("plugins_search")), u"failed"_s);',
                            'QVERIFY(message(f.run("plugins_search")).startsWith(u"连不上插件库"_s)); // 随包的照样列出'),
                           # Linux 打开插件要带 --confirm，有高危接口的还要在窗口里点确认。
                           ('answer = f.run("plugins_switch", {{u"id"_s, u"me.hello"_s}, {u"on"_s, true}});',
                            'answer = f.run("plugins_switch", {{u"id"_s, u"me.hello"_s}, {u"on"_s, true}, {u"confirm"_s, true}});'),
                           ('{{u"id"_s, id}, {u"on"_s, on}}); };', '{{u"id"_s, id}, {u"on"_s, on}, {u"confirm"_s, true}}); };'),
                           ('''        answer = turn(u"me.hello"_s, true);
        QCOMPARE(state(answer), u"done"_s);
        QCOMPARE(message(answer), u"已打开 你好"_s);
        QCOMPARE(pluginOf(answer).value(u"state"_s).toString(), u"on"_s);
        QVERIFY(f.asked.isEmpty());
        QVERIFY(f.config(u"me.hello"_s).enabled);''',
                            '''        answer = f.run("plugins_switch", {{u"id"_s, u"me.hello"_s}, {u"on"_s, true}});
        QCOMPARE(answer.value(u"code"_s).toString(), u"confirm_required"_s);
        QVERIFY(message(answer).contains(u"联网"_s) && message(answer).contains(u"非官方插件"_s));
        QVERIFY(f.asked.isEmpty());
        answer = turn(u"me.hello"_s, true);
        QCOMPARE(state(answer), u"done"_s);
        QVERIFY(f.asked.isEmpty());
        QVERIFY(f.config(u"me.hello"_s).enabled);
        // 有高危接口的，以前同意过也要在窗口里点确认。
        write(f.userDir + u"/me.danger/plugin.json"_s, manifest(u"me.danger"_s, u"1.0.0"_s, u"input:keyboard"_s));
        f.host->catalog().scan();
        f.config(u"me.danger"_s).confirmed = {u"input:keyboard"_s};
        f.apply();
        QCOMPARE(state(turn(u"me.danger"_s, true)), u"asking"_s);
        QCOMPARE(f.asked, QStringList {u"enable me.danger"_s});
        QVERIFY(!f.config(u"me.danger"_s).enabled);
        f.asked.clear();''')],
    'tst_pluginui': [('findExecutable(u"python"_s)', 'findExecutable(u"python3"_s)')],
}
CUT = {
    'tst_plugin': [('bool elevated()', 'bool processGone(', 'bool elevated() { return false; }\n\n'),
                   ('bool processGone(', 'bool writeFile(',
                    'bool processGone(quint32 pid, int ms)\n{\n    return QTest::qWaitFor([&] { return !QFileInfo::exists(u"/proc/%1"_s.arg(pid)); }, ms);\n}\n\n'),
                   ('// A trampoline as uv after', '// The Python the plugins get goes back', '')],
    'tst_pluginui': [('        RECT rect {};\n', '    }\n', '')],
}
DROP = ('KnownFolderOverride.h', 'platform/Power.h', 'platform/ScintillaText.h', 'platform/SelectedText.h', 'Sandbox.h',
        '<aclapi.h>', '<sddl.h>', '<shlobj.h>')

source, target = map(Path, sys.argv[1:])
text = source.read_text('utf-8')
name = source.stem


def between(start, end):
    first = text.index(start)
    return first, text.index(end, first + len(start))


for header in DROP:
    text = re.sub(r'#include ["<]?%s[">]?\n' % re.escape(header), '', text)
for start, end, instead in CUT.get(name, []):
    first, last = between(start, end)
    text = text[:first] + instead + text[last:]
for names in SKIP[name].values():
    for method in names.split():
        match = re.search(r'^    void %s\(\)\n    \{\n.*?\n    \}\n' % method, text, re.M | re.S)
        if not match:
            sys.exit(f'Review {name}::{method}: not found')
        text = text[:match.start()] + text[match.end():]
for before, after in EDIT.get(name, []):
    if text.count(before) != 1:
        sys.exit(f'Review {name}: {before}')
    text = text.replace(before, after)
text = text.replace('__FILE__', '"%s"' % source.resolve())
if name == 'tst_plugin':
    text = text.replace('fake.exe', 'fake').replace('.isJunction()', '.isSymLink()')
target.parent.mkdir(parents=True, exist_ok=True)
if not target.exists() or target.read_text('utf-8') != text:
    target.write_text(text, 'utf-8')
