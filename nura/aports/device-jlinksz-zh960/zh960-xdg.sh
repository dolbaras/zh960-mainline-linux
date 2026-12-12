# ZH960: свой каталог данных первым — в /usr/share/zh960/applications лежат скрывающие (NoDisplay) копии ярлыков
# программ, которые нельзя удалить (их требует метапакет postmarketos-ui-phosh), напр. GNOME Software (GTK4).
[ -n "$XDG_DATA_DIRS" ] || XDG_DATA_DIRS=/usr/local/share:/usr/share
case ":$XDG_DATA_DIRS:" in *:/usr/share/zh960:*) ;; *) XDG_DATA_DIRS=/usr/share/zh960:$XDG_DATA_DIRS ;; esac
export XDG_DATA_DIRS
