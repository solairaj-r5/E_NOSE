#ifndef UI_H
#define UI_H

#include "esp_err.h"

esp_err_t ui_init(void);

void ui_show_home(void);
void ui_show_bios(void);
void ui_show_dashboard(void);
void ui_show_wifi(void);
void ui_show_ota(void);

void ui_show_bmp280(void);
void ui_show_dht11(void);
void ui_show_ens160(void);
void ui_show_mq135(void);
void ui_show_mq4(void);
void ui_show_soil(void);

void ui_update(void);

#endif
