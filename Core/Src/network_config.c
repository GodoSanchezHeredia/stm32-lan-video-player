#include "network_config.h"
#include "usart.h"
#include "lwip/dhcp.h"
#include <stdio.h>
#include <string.h>

#define CONFIG_MAGIC 0x4E455431U
#define DHCP_TIMEOUT_MS 10000U

typedef struct {
    uint32_t dhcp;
    ip4_addr_t ip, mask, gateway;
} NetworkSettings;

typedef struct {
    uint32_t sequence;
    NetworkSettings settings;
    uint32_t checksum;
    uint32_t magic;
} FlashRecord;

typedef enum {
    WAITING_FOR_LINK,
    ACQUIRING_LEASE,
    LEASED,
    FALLBACK,
} DhcpState;

extern uint32_t __net_config_a[], __net_config_b[];
static const uint32_t *const slots[] = {__net_config_a, __net_config_b};
static const uint32_t sectors[] = {FLASH_SECTOR_6, FLASH_SECTOR_7};
_Static_assert(sizeof(FlashRecord) == 7U * sizeof(uint32_t), "Flash record layout");

static struct netif *interface;
static NetworkSettings settings;
static int active_slot = -1;
static uint32_t sequence;
static DhcpState dhcp_state;
static uint32_t dhcp_started;

static uint8_t rx_byte;
static char command[80];
static unsigned command_length;
static bool invalid_command;
static volatile bool command_ready;

static NetworkSettings defaults(void)
{
    NetworkSettings defaults = {0};
    IP4_ADDR(&defaults.ip, 192, 168, 4, 20);
    IP4_ADDR(&defaults.mask, 255, 255, 255, 0);
    return defaults;
}

static bool usable_host(uint32_t address, uint32_t host_mask)
{
    const uint32_t first_octet = address >> 24;
    const uint32_t host = address & host_mask;
    return first_octet != 0 && first_octet != 127 && first_octet < 224 &&
           (host_mask <= 1 || (host != 0 && host != host_mask));
}

static bool valid_settings(const NetworkSettings *candidate)
{
    if (candidate->dhcp != 0) {
        return candidate->dhcp == 1;
    }
    const uint32_t ip = lwip_ntohl(ip4_addr_get_u32(&candidate->ip));
    const uint32_t mask = lwip_ntohl(ip4_addr_get_u32(&candidate->mask));
    const uint32_t gateway = lwip_ntohl(ip4_addr_get_u32(&candidate->gateway));
    const uint32_t host_mask = ~mask;
    return mask != 0 && (host_mask & (host_mask + 1U)) == 0 && usable_host(ip, host_mask) &&
           (gateway == 0 || (gateway != ip && (gateway & mask) == (ip & mask) &&
                             usable_host(gateway, host_mask)));
}

static uint32_t record_checksum(const FlashRecord *record)
{
    const uint32_t values[] = {record->sequence, record->settings.dhcp,
                               record->settings.ip.addr, record->settings.mask.addr,
                               record->settings.gateway.addr};
    uint32_t checksum = 2166136261U;
    for (unsigned i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
        checksum = (checksum ^ values[i]) * 16777619U;
    }
    return checksum;
}

static FlashRecord read_slot(unsigned slot)
{
    FlashRecord record;
    memcpy(&record, slots[slot], sizeof(record));
    return record;
}

static void load_settings(void)
{
    settings = defaults();
    for (unsigned slot = 0; slot < sizeof(slots) / sizeof(slots[0]); ++slot) {
        const FlashRecord record = read_slot(slot);
        const uint32_t advance = record.sequence - sequence;
        if (record.magic == CONFIG_MAGIC && record.checksum == record_checksum(&record) &&
            valid_settings(&record.settings) &&
            (active_slot < 0 || (advance != 0 && advance < 0x80000000U))) {
            active_slot = (int)slot;
            sequence = record.sequence;
            settings = record.settings;
        }
    }
}

static bool store_settings(const NetworkSettings *candidate)
{
    const unsigned target = active_slot == 0 ? 1U : 0U;
    FlashRecord record = {.sequence = sequence + 1U, .settings = *candidate, .magic = CONFIG_MAGIC};
    record.checksum = record_checksum(&record);
    uint32_t words[sizeof(record) / sizeof(uint32_t)];
    memcpy(words, &record, sizeof(words));

    if (HAL_FLASH_Unlock() != HAL_OK) {
        return false;
    }
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP | FLASH_FLAG_ALL_ERRORS);
    FLASH_EraseInitTypeDef erase = {.TypeErase = FLASH_TYPEERASE_SECTORS,
                                  .Sector = sectors[target], .NbSectors = 1,
                                  .VoltageRange = FLASH_VOLTAGE_RANGE_3};
    uint32_t erase_error;
    HAL_StatusTypeDef result = HAL_FLASHEx_Erase(&erase, &erase_error);
    /* Program the signature last. The other sector remains valid if power is lost. */
    for (unsigned i = 0; result == HAL_OK && i < sizeof(words) / sizeof(words[0]); ++i) {
        result = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, (uint32_t)(uintptr_t)(slots[target] + i),
                                   words[i]);
    }
    HAL_FLASH_Lock();
    SCB_InvalidateDCache_by_Addr((uint32_t *)(uintptr_t)slots[target], sizeof(record));
    const FlashRecord stored = read_slot(target);
    return result == HAL_OK && memcmp(&stored, &record, sizeof(record)) == 0;
}

static void use_fallback(void)
{
    const NetworkSettings fallback = defaults();
    dhcp_release_and_stop(interface);
    netif_set_addr(interface, &fallback.ip, &fallback.mask, &fallback.gateway);
    dhcp_state = FALLBACK;
}

static void service_dhcp(void)
{
    if (settings.dhcp == 0) {
        return;
    }
    if (!netif_is_link_up(interface)) {
        if (dhcp_state != WAITING_FOR_LINK) {
            const ip4_addr_t zero = {0};
            dhcp_release_and_stop(interface);
            netif_set_addr(interface, &zero, &zero, &zero);
            dhcp_state = WAITING_FOR_LINK;
        }
        return;
    }
    if (dhcp_state == FALLBACK) {
        return;
    }
    if (dhcp_state == WAITING_FOR_LINK) {
        dhcp_started = HAL_GetTick();
        dhcp_state = ACQUIRING_LEASE;
        if (dhcp_start(interface) != ERR_OK) {
            use_fallback();
        }
    } else if (dhcp_supplied_address(interface)) {
        dhcp_state = LEASED;
    } else if (dhcp_state == LEASED) {
        dhcp_started = HAL_GetTick();
        dhcp_state = ACQUIRING_LEASE;
    } else if (HAL_GetTick() - dhcp_started >= DHCP_TIMEOUT_MS) {
        use_fallback();
    }
}

static void send_reply(const char *message)
{
    HAL_UART_Transmit(&huart1, (const uint8_t *)message, (uint16_t)strlen(message), 25);
}

static void send_status(void)
{
    static const char *const states[] = {"link-down", "acquiring", "leased", "fallback"};
    char ip[16], mask[16], gateway[16], reply[112];
    ip4addr_ntoa_r(netif_ip4_addr(interface), ip, sizeof(ip));
    ip4addr_ntoa_r(netif_ip4_netmask(interface), mask, sizeof(mask));
    ip4addr_ntoa_r(netif_ip4_gw(interface), gateway, sizeof(gateway));
    snprintf(reply, sizeof(reply), "OK mode=%s state=%s ip=%s mask=%s gateway=%s link=%u\r\n",
             settings.dhcp ? "dhcp" : "static", settings.dhcp ? states[dhcp_state] : "static",
             ip, mask, gateway, (unsigned)!!netif_is_link_up(interface));
    send_reply(reply);
}

static bool parse_address(const char *text, ip4_addr_t *address)
{
    char canonical[16];
    return text != NULL && ip4addr_aton(text, address) &&
           ip4addr_ntoa_r(address, canonical, sizeof(canonical)) != NULL &&
           strcmp(text, canonical) == 0;
}

static void service_command(bool player_idle)
{
    const char *operation = strtok(command, " \t");
    if (operation == NULL) {
        send_reply("ERR syntax\r\n");
        return;
    }
    if (strcmp(operation, "show") == 0 && strtok(NULL, " \t") == NULL) {
        send_status();
        return;
    }

    NetworkSettings candidate = defaults();
    if (strcmp(operation, "dhcp") == 0 && strtok(NULL, " \t") == NULL) {
        candidate.dhcp = 1;
    } else if (strcmp(operation, "static") == 0) {
        const char *ip = strtok(NULL, " \t");
        const char *mask = strtok(NULL, " \t");
        const char *gateway = strtok(NULL, " \t");
        if (!parse_address(ip, &candidate.ip) || !parse_address(mask, &candidate.mask) ||
            (gateway != NULL && !parse_address(gateway, &candidate.gateway)) ||
            strtok(NULL, " \t") != NULL || !valid_settings(&candidate)) {
            send_reply("ERR address\r\n");
            return;
        }
    } else {
        send_reply("ERR syntax\r\n");
        return;
    }

    if (memcmp(&candidate, &settings, sizeof(settings)) == 0) {
        send_status();
    } else if (!player_idle) {
        send_reply("ERR busy\r\n");
    } else if (!store_settings(&candidate)) {
        send_reply("ERR flash\r\n");
    } else {
        send_reply("OK saved\r\n");
        NVIC_SystemReset();
    }
}

void USART1_IRQHandler(void)
{
    HAL_UART_IRQHandler(&huart1);
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *uart)
{
    if (uart != &huart1) {
        return;
    }
    if (!command_ready) {
        if (rx_byte == '\r' || rx_byte == '\n') {
            if (command_length != 0 || invalid_command) {
                command[invalid_command ? 0 : command_length] = '\0';
                command_length = 0;
                invalid_command = false;
                __DMB();
                command_ready = true;
            }
        } else if ((rx_byte < 32 && rx_byte != '\t') || rx_byte > 126 ||
                   command_length >= sizeof(command) - 1U) {
            invalid_command = true;
        } else if (!invalid_command) {
            command[command_length++] = (char)rx_byte;
        }
    }
    HAL_UART_Receive_IT(uart, &rx_byte, 1);
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *uart)
{
    if (uart == &huart1) {
        if (!command_ready) {
            invalid_command = true;
        }
        HAL_UART_Receive_IT(uart, &rx_byte, 1);
    }
}

void NetworkConfig_Init(struct netif *netif)
{
    interface = netif;
    load_settings();
    if (settings.dhcp == 0) {
        netif_set_addr(interface, &settings.ip, &settings.mask, &settings.gateway);
    }
    MX_USART1_UART_Init();
    HAL_NVIC_SetPriority(USART1_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
    if (HAL_UART_Receive_IT(&huart1, &rx_byte, 1) != HAL_OK) {
        Error_Handler();
    }
}

void NetworkConfig_Poll(bool player_idle)
{
    service_dhcp();
    if (command_ready) {
        __DMB();
        service_command(player_idle);
        __DMB();
        command_ready = false;
    }
}
