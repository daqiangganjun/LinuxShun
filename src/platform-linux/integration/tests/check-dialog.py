import gi
import sys
gi.require_version('Atspi','2.0')
from gi.repository import Atspi as A
A.init()


def check(node):
    if node is None:
        return
    if node.get_role() == A.Role.TEXT and node.get_text_iface():
        if A.Text.get_text(node, 0,-1) == sys.argv[1]:
            sys.exit(0)
    if node.get_name() == sys.argv[1]:
        sys.exit(0)
    if node.get_role() not in (A.Role.MENU_BAR,A.Role.MENU,A.Role.TREE,A.Role.TABLE):
        for i in range(min(node.get_child_count(),80)):
            check(node.get_child_at_index(i))


for app in (A.get_desktop(0).get_child_at_index(i) for i in range(A.get_desktop(0).get_child_count())):
    if app.get_accessible_id() != 'org.kde.dolphin':
        check(app)
sys.exit("Expected dialog field missing")
