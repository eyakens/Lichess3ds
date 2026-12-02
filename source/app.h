#ifndef APP_H
#define APP_H

#include <3ds.h>
#include <stdbool.h>

void app_init(void);
void app_update(u32 keys_down);
void app_draw(void);
void app_exit(void);
bool app_exit_requested(void);

#endif
