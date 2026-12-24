#!/usr/bin/perl
use strict;
use warnings;
use utf8;
binmode STDOUT, ':encoding(UTF-8)';
chdir "$ENV{ROOT}" if $ENV{ROOT};
my $base = '03859482';
my @files = qw(App AppSettingsWindow AppLauncherWindow AppHotkeys AppTray);
my %status;
for my $file (@files) {
    my $path = "src/app/$file.cpp";
    open my $patch, '-|', 'git','diff','--no-ext-diff','--no-color','--unified=0',$base,'--',$path or die;
    my ($line,%insert);
    while (<$patch>) {
        if (/^@@ .*?\+(\d+)/) { $line=$1; next; }
        die "Deleted upstream line: $_" if /^-(?!-- )/;
        $insert{$line++}=1 if /^\+(?!\+\+ )/;
    }
    close $patch or die;
    open my $source, '<', $path or die;
    my (@stack,@active,@lines);
    my $on = 1;
    while (<$source>) {
        if ($insert{$.}) {
            if (/^#ifdef (Q_OS_WIN|_WIN32|Q_OS_LINUX|__linux__)$/) {
                push @stack,$on;
                $on = $on && ($1 eq 'Q_OS_LINUX' || $1 eq '__linux__');
            } elsif (/^#else$/) { $on=$stack[-1] && !$on; }
            elsif (/^#endif$/) { $on=pop @stack; }
            next;
        }
        push @active,$on;
        push @lines,$_;
    }
    close $source;
    my $original=join('',@lines);
    open my $git,'-|','git','show',"$base:$path" or die;
    die "$file has changed upstream code" unless $original eq do {local $/; <$git>};
    close $git or die;
    while ($original =~ /\bconnect\s*\(\s*[^,;]+,\s*&(\w+)::(\w+)\s*,\s*([^,;\n]+)/g) {
        my ($type,$signal,$receiver,$pos)=($1,$2,$3,$-[0]);
        next unless $type =~ /^(Launcher|SettingsEditor|Clipboard|Backup|Updater)$/
            || $receiver =~ /^(m_(launcher|clipboard|backup|updater|settingsEditor)\.get\(\)|editor)$/;
        my $n = substr($original,0,$pos) =~ tr/\n//;
        push @{$status{"$type\::$signal"}},[$file,$n+1,$active[$n]];
    }
}
my %other = (
    'Launcher::contextFolderNeeded' => '读取前台资源管理器目录',
    'Launcher::currentRowChanged' => '资源管理器选中跟随',
    'Launcher::pointedRowChanged' => '资源管理器指向跟随',
    'Launcher::resultsReplaced' => '资源管理器选中跟随',
    'Launcher::fieldReported' => 'Windows 任务栏输入镜像',
    'Launcher::scopeChanged' => 'Windows 任务栏占位文本',
    'Launcher::namesShown' => '资源管理器打字与 DWM 揭示',
    'Launcher::elevatedRestartRequested' => 'UAC 提权',
    'Clipboard::keysReleased' => 'Windows 键盘路由',
    'Clipboard::fieldRequested' => '外部粘贴目标回焦',
    'SettingsEditor::dialogRuleLearnRequested' => 'Windows 文件对话框',
    'SettingsEditor::dialogRulesFileRequested' => 'Windows 文件对话框',
    'SettingsEditor::elevatedRestartRequested' => 'UAC 提权',
    'SettingsEditor::explorerRestartRequested' => 'Explorer 重启',
    'SettingsEditor::giveBackRequested' => '归还 Windows 系统键',
    'SettingsEditor::indexServiceInstallRequested' => 'NTFS 服务安装',
    'SettingsEditor::opusRestarted' => 'Directory Opus',
    'Updater::installChanged' => '仅打开 Release',
    'Updater::installStarted' => '无安装或插件下载',
    'PluginUpdates::followed' => '无联动安装',
    'PluginUpdates::followProgressChanged' => '无联动安装',
);
my %later = (
    'Clipboard::activeChanged' => '全局快粘与失效记录清理',
    'Clipboard::clipboardWriteStarted' => '截图插件写入协调',
    'Clipboard::clipboardWritten' => '截图插件写入协调',
    'Clipboard::copied' => '复制音效',
    'Clipboard::entryHotkeysChanged' => '单条全局粘贴',
    'Clipboard::holdInterrupted' => '长按粘贴',
    'Clipboard::holdPicked' => '长按粘贴',
    'Clipboard::hotkeyRequested' => '单条全局粘贴',
    'Clipboard::lanSendRequested' => '局域网插件',
    'Clipboard::lanSendSetupRequested' => '局域网插件',
    'SettingsEditor::clipboardEntryHotkeyRequested' => '单条全局粘贴',
    'SettingsEditor::clipboardImportCancelled' => '剪贴板导入',
    'SettingsEditor::clipboardImportRequested' => '剪贴板导入',
    'SettingsEditor::clipboardRestoreRequested' => '剪贴板还原',
    'SettingsEditor::copySoundRequested' => '复制音效',
    'SettingsEditor::diagnosticsExportRequested' => '诊断导出',
    'SettingsEditor::folderVerifyRequested' => '目录验证依赖索引服务',
    'SettingsEditor::giveBackMemoryRequested' => '内存诊断',
    'SettingsEditor::shareAcceptRequested' => '网络共享',
    'SettingsEditor::shareVerifyRequested' => '网络共享',
    'SettingsEditor::signInRequested' => '共享登录',
    'ClipImportJob::progress' => '剪贴板导入',
    'OcrModel::changed' => 'OCR 插件',
    'OcrPackage::changed' => 'OCR 插件',
);
my %connected = (
    'SettingsEditor::edited' => '设置页已接通，Windows 引导页不适用',
    'Launcher::keysRequested' => '按键模拟返回明确不可用通知',
    'Launcher::featureRequested' => '依功能分派',
    'Launcher::folderAddRequested' => '保存设置并提交索引选项',
    'Launcher::excludeFolderRequested' => '保存设置并提交索引选项',
    'Launcher::restoreFolderRequested' => '保存设置并提交索引选项',
    'Launcher::pluginSettingsRequested' => '跳转到插件页',
    'Launcher::contentIndexRequested' => '配置层，实际索引由后续任务提供',
    'SettingsEditor::featureRequested' => '内置功能跳转，插件提示不可用',
);
print "| 信号 | 上游行号 | Linux 状态 | 说明 |\n|---|---|---|---|\n";
for my $key (sort keys %status) {
    my @sites = @{$status{$key}};
    my $wired = grep {$_->[2]} @sites;
    my $where = join('、',map {($_->[0] eq 'App' ? 'A' : 'S').$_->[1]} @sites);
    $later{$key}='截图和贴图插件' if $key =~ /::(pinText|pin|editPicture|edit)Requested$/;
    my ($label,$reason);
    if ($wired) { $label='已接通'; $reason=$connected{$key}//''; }
    elsif ($other{$key}) { $label='不适用'; $reason=$other{$key}; }
    elsif ($later{$key}) { $label='依赖后续任务，入口已灰显并说明'; $reason=$later{$key}; }
    else { die "Unclassified connection: $key\n"; }
    print "| $key | $where | $label | $reason |\n";
}
