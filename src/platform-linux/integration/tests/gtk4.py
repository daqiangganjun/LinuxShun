"""直接使用 Ubuntu 自带的 GTK 4 运行库，不依赖开发包或 GTK 4 的 GIR。"""
import os
import sys
from ctypes import CDLL, CFUNCTYPE, c_void_p, c_int, c_char_p, string_at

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
folder_only = sys.argv[1] == 'bar_gtk4folder'
win = c_void_p(create(b'File chooser', parent, 2 if folder_only else int(save), b'Cancel', -6, b'Select', -3, None))
if save:
    gtk.gtk_file_chooser_set_current_name(win, b'save-this.txt')
if folder_only:
    signal = CFUNCTYPE(None, c_void_p, c_int, c_void_p)
    def answered(chooser, response, data):
        print('response', response, flush=True)
        os._exit(0)
    keep = signal(answered)
    gtk.g_signal_connect_data.argtypes = [c_void_p,c_char_p,signal,c_void_p,c_void_p,c_int]
    gtk.g_signal_connect_data(win, b'response', keep, None, None, 0)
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
