#include "sdkconfig.h"

#if CONFIG_DIGIBRIDGE_P4_ETHERNET
#include "ethernet_network.h"

#include "esp_eth.h"
#include "esp_log.h"
#include "esp_netif.h"

void start_p4_ethernet(esp_event_handler_t handler)
{
    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.phy_addr = 1;
    phy_config.reset_gpio_num = 51;
    eth_esp32_emac_config_t emac_config = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    emac_config.interface = EMAC_DATA_INTERFACE_RMII;
    emac_config.smi_gpio.mdc_num = 31;
    emac_config.smi_gpio.mdio_num = 52;
    emac_config.clock_config.rmii.clock_mode = EMAC_CLK_EXT_IN;
    emac_config.clock_config.rmii.clock_gpio = 50;
    emac_config.emac_dataif_gpio.rmii.tx_en_num = 49;
    emac_config.emac_dataif_gpio.rmii.txd0_num = 34;
    emac_config.emac_dataif_gpio.rmii.txd1_num = 35;
    emac_config.emac_dataif_gpio.rmii.crs_dv_num = 28;
    emac_config.emac_dataif_gpio.rmii.rxd0_num = 29;
    emac_config.emac_dataif_gpio.rmii.rxd1_num = 30;
    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac_config, &mac_config);
    ESP_ERROR_CHECK(mac ? ESP_OK : ESP_ERR_NO_MEM);
    esp_eth_phy_t *phy = esp_eth_phy_new_generic(&phy_config);
    ESP_ERROR_CHECK(phy ? ESP_OK : ESP_ERR_NO_MEM);
    esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t handle = nullptr;
    ESP_ERROR_CHECK(esp_eth_driver_install(&config, &handle));

    esp_netif_config_t netif_config = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *netif = esp_netif_new(&netif_config);
    ESP_ERROR_CHECK(netif ? ESP_OK : ESP_ERR_NO_MEM);
    esp_eth_netif_glue_handle_t glue = esp_eth_new_netif_glue(handle);
    ESP_ERROR_CHECK(glue ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(esp_netif_attach(netif, glue));
    ESP_ERROR_CHECK(esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, handler, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, handler, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_LOST_IP, handler, nullptr));
    ESP_LOGI("ethernet", "Starting Ethernet DHCP");
    ESP_ERROR_CHECK(esp_eth_start(handle));
}
#endif
