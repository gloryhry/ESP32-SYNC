#include "sdkconfig.h"
#if CONFIG_SYNC_BOARD_CORE
#include "esp_rom_sys.h"
#include "esp_rom_uart.h"
#include "hal/gpio_ll.h"
#include "soc/io_mux_reg.h"

// The application console stays on native USB so panic/stdio cannot use Seeker.
void bootloader_hooks_include(void) {}

void bootloader_after_init(void)
{
    gpio_ll_func_sel(&GPIO, 21, FUNC_U0TXD_U0TXD);
    esp_rom_output_set_as_console(0);
    esp_rom_uart_set_clock_baudrate(0, 40000000, 115200);
    esp_rom_install_uart_printf();
    esp_rom_printf("CORE bootloader: selecting application\n");
}
#endif
