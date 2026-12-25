import os
import sys
import gi

gi.require_version('Gtk','3.0')
from gi.repository import Gtk

save = sys.argv[1]=='gtks'
folder = sys.argv[1]=='bar_gtkfolder'
parent=Gtk.Window(title="GTK parent")
parent.show_all()
while not parent.is_active():
    Gtk.main_iteration_do(True)
chooser = Gtk.FileChooserDialog(transient_for=parent,title="Test", action=Gtk.FileChooserAction.SAVE if save
    else Gtk.FileChooserAction.SELECT_FOLDER if folder else Gtk.FileChooserAction.OPEN)
chooser.add_buttons("Cancel",-6,"OK",-3)
chooser.set_current_folder(os.path.expanduser('~/资料'))
if save:
    chooser.set_current_name('save-this.txt')
chooser.connect('current-folder-changed', lambda obj: print(obj.get_current_folder(),flush=True))
response = chooser.run()
if folder:
    print('response',response,chooser.get_filename(),flush=True)
