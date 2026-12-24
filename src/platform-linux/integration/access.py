"""仅在 KWin 确认的进程内识别原生文件选择器与 Dolphin 文件视图。"""
import json
import re
import os
from urllib.parse import unquote
import sys

import gi
gi.require_version('Atspi', '2.0')
from gi.repository import Atspi as A

A.set_timeout(300, 450)
A.init()
S = A.StateType
R = A.Role


def children(node):
    for i in range(min(node.get_child_count(), 96)):
        item = node.get_child_at_index(i)
        if item:
            yield item


def walk(root):
    queue = [(root, 0)]
    for node, depth in queue:
        yield node
        if depth > 15 or len(queue) > 600 or node.get_role() in (
                R.LIST, R.TABLE, R.TREE, R.TREE_TABLE, R.MENU, R.MENU_BAR, R.DOCUMENT_WEB):
            continue
        queue.extend((child, depth + 1) for child in children(node))


def has(node, *states):
    current = node.get_state_set()
    return all(current.contains(state) for state in states)


def local_directory(node):
    description = node.get_description() or ''
    pos = description.find('file:///')
    if pos < 0:
        return ''
    path = description[pos+7:]
    if not os.path.isdir(path):
        path = unquote(path)
    return path if os.path.isdir(path) else ''


def dolphin_folders(desktop):
    result = []
    for app in children(desktop):
        if app.get_accessible_id() != 'org.kde.dolphin':
            continue
        for window in children(app):
            for node in walk(window):
                if (node.get_accessible_id() or "").endswith('.DolphinItemListView'):
                    folder = local_directory(node)
                    if folder:
                        result.append(folder)
    return result


def inspect(request):
    desktop = A.get_desktop(0)
    pid = request['pid']
    apps = [app for app in children(desktop) if app.get_process_id() == pid]
    active = [(app, w) for app in apps for w in children(app) if has(w, S.ACTIVE)]
    if len(active) != 1:
        return {}
    app, window = active[0]
    role = window.get_role()
    ident = window.get_accessible_id() or ''
    kind = ''
    if role == R.FRAME and app.get_accessible_id() == 'org.kde.dolphin':
        match = re.fullmatch(r'QApplication\.Dolphin#(\d+)', ident)
        if not match:
            return {}
        views = [n for n in walk(window) if (n.get_accessible_id() or '').endswith('.DolphinView')
                 and has(n, S.FOCUSED)]
        if len(views) != 1:
            return {}
        result = dict(kind='dolphin', window=window.path)
        if not request.get('selection'):
            return result
        # 直接读取本地文件视图的选区，不向文件管理器发复制命令。
        for view in walk(views[0]):
            if not (view.get_accessible_id() or '').endswith('.DolphinItemListView'):
                continue
            if not has(view, S.ACTIVE) or view.get_n_selected_children() < 1:
                continue
            entry = view.get_selected_child(0)
            folder = local_directory(view)
            name = entry.get_name()
            if folder and has(entry, S.SELECTED) and name and '/' not in name and name not in ('.','..'):
                path = os.path.join(folder, name)
                if os.path.lexists(path) and has(window, S.ACTIVE) and has(views[0], S.FOCUSED):
                    result['path'] = path
            break
        return result
    if role == R.DIALOG and any('KFileWidget' in (n.get_accessible_id() or '').split('.')
                                for n in walk(window)):
        kind = 'kde'
    elif role == R.DIALOG and ident == 'GtkFileChooserDialog':
        controls = {n.get_accessible_id() for n in walk(window)}
        if {'browse_header_stack', 'browse_files_stack'} <= controls:
            kind = 'gtk'
    elif role == R.FILE_CHOOSER and any(n != window and n.get_role() == R.FILE_CHOOSER for n in walk(window)):
        kind = 'gtk'
    if not kind:
        return {}
    result = dict(kind=kind, window=window.path)
    if request.get('directory') and not os.path.isdir(request['directory']):
        return {}
    if request.get('folders'):
        result['folders'] = dolphin_folders(desktop)
    if 'recent' in request:
        result['recent'] = []
        for path in request['recent']:
            if path.startswith('/') and '\0' not in path:
                directory = path if os.path.isdir(path) else os.path.dirname(path)
                if os.path.isdir(directory):
                    result['recent'].append(directory)
    if 'text' not in request:
        return result
    if window.path != request['window'] or request['kind'] != kind:
        return {}
    fields = [n for n in walk(window) if n.get_role() == R.TEXT and has(n, S.FOCUSED, S.EDITABLE, S.SENSITIVE if ident == "GtkFileChooserDialog" else S.ENABLED)]
    if len(fields) != 1:
        return {}
    field = fields[0]
    if kind == 'kde':
        name = field.get_accessible_id() or ''
        if '.KFileWidget.' not in name or not name.endswith('.KUrlNavigator.KUrlComboBox.KLineEdit'):
            return {}
    else:
        # GTK 另存为的文件名框在内部 FileChooserWidget 外部。
        node = field.get_parent()
        ancestors = set()
        while node and node != window and node.get_role() != R.FILE_CHOOSER:
            ancestors.add(node.get_accessible_id())
            node = node.get_parent()
        if not node:
            return {}
        if ident == 'GtkFileChooserDialog' and 'location_entry_box' in ancestors:
            pass
        elif node == window:
            if ident == 'GtkFileChooserDialog' and 'headerbar' not in ancestors:
                return {}
            result['filename'] = A.Text.get_text(field, 0, -1)
            result['field'] = field.path
        elif 'placeholder-text' not in field.get_attributes():
            return {}
    if 'restore' in request:
        if field.path != request['restore'] or 'filename' not in result:
            return {}
        # 目标只有一个子目录时，GTK 自动补全并选中整个目录名。
        value = result['filename']
        if value:
            if not value.endswith('/') or A.Text.get_n_selections(field) != 1:
                return {}
            selected = A.Text.get_selection(field, 0)
            if selected.start_offset != 0 or selected.end_offset != len(value):
                return {}
    if not has(window, S.ACTIVE) or not has(field, S.FOCUSED):
        return {}
    value = request['text']
    if not field.get_editable_text_iface().set_text_contents(value):
        return {}
    if A.Text.get_text(field, 0, -1) != value or not has(field, S.FOCUSED) or not has(window, S.ACTIVE):
        return {}
    return result


if __name__ == '__main__':
    try:
        print(json.dumps(inspect(json.load(sys.stdin))))
    except Exception as error:
        print('Accessibility request unavailable:', type(error).__name__, file=sys.stderr)
        print('{}')
