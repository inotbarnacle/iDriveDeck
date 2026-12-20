#define ID6_N57_CONTROL
#include "plugin_factory.h"
#ifdef ID6_COMPANION
#include "companion_surface.h"
#else
#define ID6_MENU_NAME "XDriveControl"
#endif
#include "diagnostic_worker.h"
#include "diagnostic_gateway.h"

#define ID6_XDRIVE_PATH "/var/opt/hmi/data/ID5/Plugins/" ID6_MENU_NAME
#define ID6_XDRIVE_WORKER "xdrive-control-qnx"
#include "xdrive_menu.h"
