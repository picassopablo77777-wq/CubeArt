#pragma once
#include <stdint.h>

// Wi‑Fi точка доступу кубика + веб-інтерфейс налаштувань і оновлення прошивки.
// Усе важке (старт/стоп Wi‑Fi) робиться у власній задачі, щоб анімація не смикалась.

void web_init();
// Увімкнути, якщо вимкнено, і навпаки (потрійне натискання кнопки)
void web_toggle();
bool web_is_on();

// Зв'язок з задачею куба: список режимів, поточний режим і запит на зміну з веб
void web_set_modes(const char *const *names, int count);
void web_set_current_mode(int mode);
int web_take_mode_request();   // -1 — запиту немає
