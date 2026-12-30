# settings for dmgbuild, see release.py
files = [defines['app']]
symlinks = {'Applications': '/Applications'}
icon = defines['app'] + '/Contents/Resources/Shlorp.icns'
background = defines['window']
format = 'ULMO'
window_rect = ((240, 180), (600, 472))
icon_size, text_size = 104, 13
icon_locations = {'Shlorp.app': (160, 165), 'Applications': (440, 165)}
default_view = 'icon-view'
show_status_bar = show_tab_view = show_toolbar = show_pathbar = show_sidebar = False
