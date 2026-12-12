#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "esp_netif.h"
#include "hamlib/rig.h"
#include "sleep.h"

int hl_usleep(rig_useconds_t usec)
{
    int result = usleep(usec);
    if (result != 0) {
        rig_debug(RIG_DEBUG_ERR, "DigiBridge CAT delay failed: %s\n", strerror(errno));
    }
    return result;
}

int hamlib_network_pipe(int fds[2])
{
    (void)fds;
    rig_debug(RIG_DEBUG_ERR, "Hamlib multicast pipes are unavailable in the K3 diagnostic\n");
    errno = ENOSYS;
    return -1;
}

int hamlib_network_address(char *ipv4, int length)
{
    if (!ipv4 || length <= 0) {
        rig_debug(RIG_DEBUG_ERR, "Invalid Hamlib network-address buffer\n");
        return 0;
    }
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("ETH_DEF");
    esp_netif_ip_info_t info;
    if (!netif || !esp_netif_is_netif_up(netif)) {
        return 0;
    }
    esp_err_t err = esp_netif_get_ip_info(netif, &info);
    if (err != ESP_OK) {
        rig_debug(RIG_DEBUG_ERR, "Hamlib Ethernet address query failed: %s\n", esp_err_to_name(err));
        return 0;
    }
    if (info.ip.addr == 0) {
        return 0;
    }
    int written = snprintf(ipv4, length, IPSTR, IP2STR(&info.ip));
    if (written <= 0 || written >= length) {
        rig_debug(RIG_DEBUG_ERR, "Cannot format Hamlib Ethernet address\n");
    }
    return written > 0 && written < length;
}
