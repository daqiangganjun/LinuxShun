#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
# 仅解释本移植新增的条件行，原有预处理指令连空白一起按字节比较。
perl - 03859482 <<'PERL'
use strict;
use warnings;
my $base = shift;
open my $patch, '-|', 'git', 'diff', '--no-ext-diff', '--no-color', '--unified=0', $base, '--', 'src', ':(exclude)src/platform-linux' or die;
my ($path, $line, %added);
while (<$patch>) {
    if (m{^\+\+\+ b/(.*)$}) { $path = $1; next }
    if (/^@@ .*?\+(\d+)/) { $line = $1; next }
    die "Removed upstream line: $_" if /^-(?!-- )/;
    $added{$path}{$line++} = 1 if /^\+(?!\+\+ )/;
}
close $patch or die "Cannot inspect diff\n";
for my $file (sort keys %added) {
    open my $src, '<', $file or die $!;
    my ($actual, $active, @parents) = ('', 1);
    while (<$src>) {
        if ($added{$file}{$.}) {
            if (/^#ifdef (Q_OS_WIN|_WIN32|_MSC_VER|Q_OS_LINUX|__linux__)$/) {
                push @parents, $active;
                $active &&= ($1 ne 'Q_OS_LINUX' && $1 ne '__linux__');
                next;
            }
            if (/^#else$/ && @parents) { $active = $parents[-1] && !$active; next }
            if (/^#endif$/ && @parents) { $active = pop @parents; next }
        }
        $actual .= $_ if $active;
    }
    close $src;
    open my $original, '-|', 'git', 'show', "$base:$file" or die;
    my $expected = do { local $/; <$original> };
    close $original or die;
    die "Windows source differs: $file\n" if @parents || $actual ne $expected;
}
printf "Windows source matches %s byte for byte in %d files\n", $base, scalar keys %added;
PERL
