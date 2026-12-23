#include "usb_cdc.h"
#include "usb_lib.h"
#include "delay.h"
#include <string.h>

/* STM32F103 packet memory offsets are byte addresses. First 32 bytes = BTABLE. */
enum { PACKET = 64, CTRL_RX = 0x20, CTRL_TX = 0x60, BULK_TX = 0xa0,
       BULK_RX = 0xe0, NOTIFY_TX = 0x120, RX_SIZE = 256 };
static uint8_t device[] = {
    18, 1, 0, 2, 2, 2, 0, PACKET, 0x83, 0x04, 0x40, 0x57, 0, 1, 0, 1, 2, 1
};
static uint8_t config[] = {
    9, 2, 67, 0, 2, 1, 0, 0x80, 50,
    9, 4, 0, 0, 1, 2, 2, 0, 0,         /* ACM control interface */
    5, 0x24, 0, 0x10, 0x01,             /* CDC 1.10 header */
    5, 0x24, 1, 0, 1,                   /* call management: data IF 1 */
    4, 0x24, 2, 2,                      /* line coding and control line state */
    5, 0x24, 6, 0, 1,                   /* union: control 0, data 1 */
    7, 5, 0x82, 3, 16, 0, 16,           /* notification IN */
    9, 4, 1, 0, 2, 0x0a, 0, 0, 0,       /* data interface */
    7, 5, 0x03, 2, PACKET, 0, 0,        /* commands OUT */
    7, 5, 0x81, 2, PACKET, 0, 0         /* measurements IN */
};
static uint8_t language[] = {4, 3, 9, 4};
static uint8_t product[] = {20,3,'L',0,'i',0,'g',0,'h',0,'t',0,' ',0,'T',0,'o',0,'F',0};
static uint8_t serial_number[50] = {50, 3}; /* 96-bit MCU ID, 24 hex digits */
#define DESC(a) {a, sizeof(a)}
static ONE_DESCRIPTOR dev_desc = DESC(device), cfg_desc = DESC(config);
static ONE_DESCRIPTOR strings[] = {DESC(language), DESC(product), DESC(serial_number)};
static uint8_t coding[8] = {0, 0xc2, 1, 0, 0, 0, 8}; /* 115200 8N1 (7 bytes on wire) */

static volatile uint8_t configured, paused, tx_busy, send_zlp, rx_armed;
/* Queue complete protocol lines; a closed/stalled port cannot block ranging. */
enum { TX_SIZE = 1024, MAX_LINE = 320 };
static uint8_t tx_queue[TX_SIZE], line[MAX_LINE];
static uint16_t tx_head, tx_tail, tx_count;
static uint8_t port_open;
static uint8_t skip_line;
static uint8_t rx[RX_SIZE];
static volatile uint8_t head, tail;
static char command[128];
static uint8_t command_len, discard_command;
volatile uint16_t wIstr;

static uint8_t *get_device(uint16_t n) {return Standard_GetDescriptorData(n, &dev_desc);}
static uint8_t *get_config(uint16_t n) {return Standard_GetDescriptorData(n, &cfg_desc);}
static uint8_t *get_string(uint16_t n)
{
    unsigned index = pInformation->USBwValue0;
    if (index >= sizeof(strings)/sizeof(strings[0])) {
        pInformation->Ctrl_Info.Usb_wLength = 0;
        return NULL;
    }
    return Standard_GetDescriptorData(n, &strings[index]);
}
static uint8_t *line_coding(uint16_t n)
{
    if (!n) {pInformation->Ctrl_Info.Usb_wLength = 7; return NULL;}
    return coding;
}
static RESULT class_data(uint8_t request)
{
    if (pInformation->USBwIndex || pInformation->USBwLength != 7 ||
        !((request == 0x20 && pInformation->USBbmRequestType == 0x21) ||
          (request == 0x21 && pInformation->USBbmRequestType == 0xa1))) return USB_UNSUPPORT;
    pInformation->Ctrl_Info.PacketSize = PACKET;
    pInformation->Ctrl_Info.CopyData = line_coding;
    pInformation->Ctrl_Info.Usb_wOffset = 0;
    line_coding(0);
    return USB_SUCCESS;
}
static void arm_rx(void);
static RESULT class_no_data(uint8_t request)
{
    if (request == 0x22 && pInformation->USBbmRequestType == 0x21 &&
        pInformation->USBwIndex == 0) {
        port_open = (pInformation->USBwValue0 & 1) != 0;
        if (!port_open) {
            tx_tail = tx_head;
            tx_count = skip_line = 0;
            head = tail = command_len = discard_command = 0;
            arm_rx();
        }
        return USB_SUCCESS;
    }
    return USB_UNSUPPORT;
}
static RESULT interface_setting(uint8_t interface, uint8_t alt)
{
    return interface < 2 && alt == 0 ? USB_SUCCESS : USB_UNSUPPORT;
}
static void configure(void)
{
    configured = pInformation->Current_Configuration != 0;
    tx_head = tx_tail = tx_count = 0;
    port_open = tx_busy = send_zlp = skip_line = 0;
    head = tail = command_len = discard_command = 0;
    SetEPType(ENDP1, EP_BULK);
    SetEPTxAddr(ENDP1, BULK_TX);
    ClearDTOG_TX(ENDP1);
    SetEPTxStatus(ENDP1, configured ? EP_TX_NAK : EP_TX_DIS);
    SetEPType(ENDP2, EP_INTERRUPT);
    SetEPTxAddr(ENDP2, NOTIFY_TX);
    ClearDTOG_TX(ENDP2);
    SetEPTxStatus(ENDP2, configured ? EP_TX_NAK : EP_TX_DIS);
    SetEPType(ENDP3, EP_BULK);
    SetEPRxAddr(ENDP3, BULK_RX);
    SetEPRxCount(ENDP3, PACKET);
    ClearDTOG_RX(ENDP3);
    rx_armed = configured;
    SetEPRxStatus(ENDP3, configured ? EP_RX_VALID : EP_RX_DIS);
}
static void reset_bus(void)
{
    paused = 0;
    pInformation->ControlState = WAIT_SETUP;
    pInformation->Current_Configuration = 0;
    pInformation->Current_Interface = 0;
    pInformation->Current_Feature = config[7];
    SetBTABLE(0);
    SetEPType(ENDP0, EP_CONTROL);
    SetEPTxStatus(ENDP0, EP_TX_STALL);
    SetEPRxAddr(ENDP0, CTRL_RX);
    SetEPTxAddr(ENDP0, CTRL_TX);
    Clear_Status_Out(ENDP0);
    SetEPRxCount(ENDP0, PACKET);
    SetEPRxValid(ENDP0);
    configure();
    SetDeviceAddress(0);
}
static void enable_usb(void)
{
    SetCNTR(CNTR_FRES);
    Delay_ms(1);
    SetCNTR(0);
    SetISTR(0);
    SetCNTR(CNTR_RESETM | CNTR_CTRM | CNTR_SUSPM | CNTR_WKUPM);
}
DEVICE Device_Table = {EP_NUM, 1};
DEVICE_PROP Device_Property = {
    enable_usb, reset_bus, NOP_Process, NOP_Process, class_data, class_no_data,
    interface_setting, get_device, get_config, get_string, NULL, PACKET
};
USER_STANDARD_REQUESTS User_Standard_Requests = {
    NOP_Process, configure, NOP_Process, NOP_Process, NOP_Process,
    NOP_Process, NOP_Process, NOP_Process, NOP_Process
};

static void arm_rx(void)
{
    /* One slot stays empty to distinguish full from empty. NAK when full. */
    if (configured && !rx_armed && (uint8_t)(tail-head-1) >= PACKET) {
        rx_armed = 1;
        SetEPRxValid(ENDP3);
    }
}
static void received(void)
{
    uint8_t packet[PACKET];
    uint16_t len = GetEPRxCount(ENDP3);
    if (len) port_open = 1; /* Some serial clients send commands without asserting DTR. */
    PMAToUserBufferCopy(packet, BULK_RX, len);
    for (uint16_t i = 0; i < len; ++i) rx[head++] = packet[i];
    rx_armed = 0;
    arm_rx();
}
static void start_tx(void)
{
    uint8_t packet[PACKET];
    unsigned count = 0;
    if (tx_busy || !configured || paused) return;
    while (tx_tail != tx_head && count < PACKET) {
        packet[count++] = tx_queue[tx_tail];
        tx_tail = (tx_tail + 1) % TX_SIZE;
    }
    if (!count && !send_zlp) return;
    send_zlp = count == PACKET;
    UserToPMABufferCopy(packet, BULK_TX, count);
    SetEPTxCount(ENDP1, count);
    tx_busy = 1;
    SetEPTxValid(ENDP1);
}
static void transmitted(void)
{
    tx_busy = 0;
    start_tx();
}
void (*pEpInt_IN[7])(void) = {transmitted, NOP_Process, NOP_Process, NOP_Process,
    NOP_Process, NOP_Process, NOP_Process};
void (*pEpInt_OUT[7])(void) = {NOP_Process, NOP_Process, received, NOP_Process,
    NOP_Process, NOP_Process, NOP_Process};

/* This spelling matches the vector table in startup_stm32f103xx.S. */
void USB_LP_CAN_RX0_IRQHandler(void)
{
    uint16_t flags = GetISTR();
    if (flags & ISTR_RESET) {SetISTR(CLR_RESET); reset_bus(); return;}
    if (flags & ISTR_WKUP) {
        SetCNTR(GetCNTR() & ~CNTR_FSUSP);
        SetISTR(CLR_WKUP);
        paused = 0;
        start_tx();
    } else if (flags & ISTR_SUSP) {
        SetCNTR(GetCNTR() | CNTR_FSUSP);
        SetISTR(CLR_SUSP);
        paused = 1;
    }
    if (flags & ISTR_CTR) CTR_LP();
}
void CDC_Init(void)
{
    const volatile uint8_t *uid = (const volatile uint8_t *)0x1ffff7e8;
    const char hex[] = "0123456789ABCDEF";
    for (unsigned i = 0; i < 12; ++i) {
        serial_number[2+i*4] = hex[uid[i] >> 4];
        serial_number[4+i*4] = hex[uid[i] & 15];
    }
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    GPIO_InitTypeDef pins = {GPIO_Pin_12, GPIO_Speed_2MHz, GPIO_Mode_Out_OD};
    GPIO_ResetBits(GPIOA, GPIO_Pin_12);
    GPIO_Init(GPIOA, &pins);
    Delay_ms(20); /* detach with the board's fixed D+ pull-up during MCU reset */
    RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_1Div5);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USB, ENABLE);
    USB_Init();
    NVIC_SetPriority(USB_LP_CAN1_RX0_IRQn, 2);
    NVIC_EnableIRQ(USB_LP_CAN1_RX0_IRQn);
    pins.GPIO_Pin = GPIO_Pin_11 | GPIO_Pin_12;
    pins.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &pins);
}
void CDC_SendByte(uint8_t byte)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (!port_open || !configured || paused || tx_count == MAX_LINE) skip_line = 1;
    if (!skip_line) line[tx_count++] = byte;
    if (byte == '\n') {
        uint16_t space = (tx_tail + TX_SIZE - tx_head - 1) % TX_SIZE;
        if (!skip_line && tx_count <= space) {
            for (unsigned i = 0; i < tx_count; ++i) {
                tx_queue[tx_head] = line[i];
                tx_head = (tx_head + 1) % TX_SIZE;
            }
            start_tx();
        }
        tx_count = skip_line = 0;
    }
    __set_PRIMASK(mask);
}
uint16_t CDC_GetLine(char *buf, uint16_t capacity)
{
    uint16_t length = 0;
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    while (tail != head) {
        char c = (char)rx[tail++];
        if (c == '\r' || c == '\n') {
            if (!discard_command && command_len && command_len < capacity) {
                length = command_len;
                memcpy(buf, command, length);
                buf[length] = 0;
            }
            command_len = discard_command = 0;
            if (length) break;
        } else if (command_len < sizeof(command)-1) command[command_len++] = c;
        else discard_command = 1;
    }
    arm_rx();
    __set_PRIMASK(mask);
    return length;
}
