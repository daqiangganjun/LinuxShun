"""直接使用 Ubuntu 自带的 GTK 4 运行库，不依赖开发包或 GTK 4 的 GIR。"""
import os
import sys
from ctypes import CDLL, c_void_p, c_int, c_char_p, string_at

gtk = CDLL('libgtk-4.so.1')
gtk.gtk_init()
create = gtk.gtk_file_chooser_dialog_new
create.argtypes = [c_char_p,c_void_p,c_int,c_char_p]
create.restype = c_void_p
save = sys.argv[1] == 'gtk4s'
gtk.gtk_window_new.restype = c_void_p
parent = c_void_p(gtk.gtk_window_new())
gtk.gtk_window_present(parent)
while not gtk.gtk_window_is_active(parent):
    gtk.g_main_context_iteration(None,1)
win = c_void_p(create(b'File chooser', parent, int(save), b'Cancel', -6, b'Select', -3, None))
if save:
    gtk.gtk_file_chooser_set_current_name(win, b'save-this.txt')
gtk.gtk_window_present(win)
gtk.gtk_file_chooser_get_current_folder.restype = c_void_p
gtk.g_file_get_path.restype = c_void_p
last = None
while True:
    gtk.g_main_context_iteration(None, 1)
    folder = c_void_p(gtk.gtk_file_chooser_get_current_folder(win))
    if folder.value:
        path = c_void_p(gtk.g_file_get_path(folder))
        if path.value:
            current = string_at(path)
            if current != last:
                print(os.fsdecode(current), flush=True)
                last = current
            gtk.g_free(path)
        gtk.g_object_unref(folder)
