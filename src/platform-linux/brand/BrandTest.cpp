// 中文界面原先直接显示上游原文（Win顺、Windows、资源管理器），这里走界面实际用的翻译出口。
#include "UiLanguage.h"

#include <QTest>

using namespace Qt::StringLiterals;

class BrandTest : public QObject {
    Q_OBJECT
private slots:
    void rewritesEveryLanguage()
    {
        QTranslator catalog;
        const auto text = [](const char* source) { return QCoreApplication::translate("SettingsWindow", source); };
        ws::uiLanguage::apply(catalog, u"linuxshun"_s, u"zh"_s);
        QCOMPARE(text("欢迎使用 Win顺"), u"欢迎使用 LinuxShun"_s);
        QCOMPARE(text("在资源管理器和桌面按 Ctrl+V"), u"在文件管理器和桌面按 Ctrl+V"_s);
        QCOMPARE(text("用 Win+V 打开剪贴板历史"), u"用 Meta+V 打开剪贴板历史"_s);
        QCOMPARE(text("让 Windows 用起来更顺手"), u"让 Linux 用起来更顺手"_s);
        QCOMPARE(text("linuxshun://search 与 LinuxShun-diagnostics.zip"), u"linuxshun://search 与 LinuxShun-diagnostics.zip"_s);
        QCOMPARE(text("语言"), u"语言"_s);
        ws::uiLanguage::apply(catalog, u"linuxshun"_s, u"en"_s);
        QCOMPARE(text("语言"), u"Language"_s);
        QCOMPARE(QCoreApplication::translate("OnboardingWindow", "欢迎使用 Win顺"), u"Welcome to LinuxShun"_s);
        ws::uiLanguage::apply(catalog, u"linuxshun"_s, u"zh"_s);
        QCOMPARE(text("语言"), u"语言"_s);
    }
    void otherDesktops()
    {
        QTranslator catalog;
        const auto text = [] { return QCoreApplication::translate("SettingsWindow", "搜索框没打字时和 Ctrl+G 列出文件管理器打开着的文件夹、收藏夹和 Win顺 最近使用的位置。"); };
        const auto full = u"搜索框没打字时和 Ctrl+G 列出文件管理器打开着的文件夹、收藏夹和 LinuxShun 最近使用的位置。"_s;
        const auto other = u"搜索框没打字时和 Ctrl+G 列出收藏夹和 LinuxShun 最近使用的位置。"_s;
        ws::uiLanguage::apply(catalog, u"linuxshun"_s, u"zh"_s);
        QCOMPARE(text(), full); // 没装判断钩子时不变
        ws::linuxtexts::nativeWords = [](const char*) { return true; };
        QCOMPARE(text(), full);
        ws::linuxtexts::nativeWords = [](const char*) { return false; };
        QVERIFY(text().startsWith(u"搜索框没打字时和 Ctrl+G 列出收藏夹"_s));
        ws::uiLanguage::apply(catalog, u"linuxshun"_s, u"en"_s);
        QVERIFY(text().startsWith(u"With an empty search box"_s));
        ws::linuxtexts::nativeWords = nullptr;
    }
};

QTEST_GUILESS_MAIN(BrandTest)
#include "BrandTest.moc"
