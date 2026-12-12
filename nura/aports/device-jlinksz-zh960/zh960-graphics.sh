export WLR_RENDERER=gles2
export WLR_NO_HARDWARE_CURSORS=1
# Mali-400 (lima) = только GLES 2.0; GTK4 требует GLES 3.0 / GL 3.3 → GL-рендер недоступен.
# Сразу выбираем программный рендер, без попыток создать EGL-контекст на каждом старте.
export GSK_RENDERER=cairo
export GDK_DISABLE=gl,vulkan
