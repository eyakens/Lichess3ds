#include <3ds.h>

#include "app.h"

int main(void) {
    app_init();

    while (aptMainLoop() && !app_exit_requested()) {
        hidScanInput();
        u32 keys = hidKeysDown();
        app_update(keys);
        app_draw();
    }

    app_exit();
    return 0;
}
