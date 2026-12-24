#include <stdint.h>
#include <zos_keyboard.h>
#include <zos_vfs.h>

uint8_t log_bytes[32], received;
void probe_poll(void) {
    uint8_t buffer[8];
    uint16_t len=sizeof(buffer);
    if (!read(DEV_STDIN,buffer,&len)) {
        for (uint8_t i=0;i<len && received<sizeof(log_bytes);++i)
            log_bytes[received++]=buffer[i];
    }
}
int main(void) {
    if (ioctl(DEV_STDIN,KB_CMD_SET_MODE,(void *)(KB_MODE_RAW|KB_READ_NON_BLOCK))) return 1;
    while (1) probe_poll();
}
