/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0.
 *
 * The UV-K10 Pro's PHY6235 BLE chip from an overlay app: USART3 (PB10 TX, PB11
 * RX, AF4, 115200 8N1), received by DMA1 channel 1 into a ring of the app.
 * BT_EN is BK4829 REG_33 bit 1.
 *
 * Measured on a radio (2026-12-24, macOS as the phone):
 * - do not poll the port without a pause, A->delay_ms(1) is enough: with
 *   82,000 polls a second, BLE connections open but the service discovery
 *   never completes. Not a matter of CPU load: delay_ms is itself a busy wait;
 * - packets are lost only when both directions overlap (300 of 300 arrive
 *   with the radio sending alone): wait for silence before sending;
 * - never send a burst of 180 bytes or more: the chip drops its first 180.
 *
 * Define BT_RING (a power of two) before including. bt_port_close() MUST run
 * before app_main returns: the resident then uses the ring's RAM as its flash
 * sector cache. BT_RING_PTR: the app gives the ring (bt_ring, on its stack) and
 * sets the registers itself, from a table in its assets (kisstnc, Bluetooth
 * build; gen_assets.py). BT_HOST replaces the registers for a test on a computer.
 */
#ifndef BT_PORT_H
#define BT_PORT_H
#include <stdint.h>
#include <stdbool.h>
#include "app_api.h"

#ifdef BT_HOST
#include "host_hw.h"
#else
#define REG(a)       (*(volatile uint32_t *)(a))
#define GPIOB_MODER  REG(0x50000400u)
#define GPIOB_PUPDR  REG(0x5000040Cu)
#define GPIOB_AFRH   REG(0x50000424u)
#define RCC_APBRSTR1 REG(0x4002102Cu)
#define RCC_AHBENR   REG(0x40021038u)
#define RCC_APBENR1  REG(0x4002103Cu)
#define RCC_APBENR2  REG(0x40021040u)
#define SYSCFG_CFGR3 REG(0x40010008u)
#define U3_SR        REG(0x40004800u)
#define U3_DR        REG(0x40004804u)
#define U3_DR_ADDR   0x40004804u
#define U3_BRR       REG(0x40004808u)
#define U3_CR1       REG(0x4000480Cu)
#define U3_CR3       REG(0x40004814u)
#define DMA_CCR1     REG(0x40020008u)
#define DMA_CNDTR1   REG(0x4002000Cu)
#define DMA_CPAR1    REG(0x40020010u)
#define DMA_CMAR1    REG(0x40020014u)
#define IRQ_OFF()    __asm volatile ("cpsid i" ::: "memory")
#define IRQ_ON()     __asm volatile ("cpsie i" ::: "memory")
#define DSB()        __asm volatile ("dsb" ::: "memory")
#define TX_PUT(b)    (U3_DR = (b))
#endif

#define BT_USART3    (1u << 18)     /* RCC_APBENR1, RCC_APBRSTR1 */
#define BT_PINS      0x00F00000u    /* PB10, PB11: two bits each */
#define BT_REG33_EN  0x0002u

#ifdef BT_RING_PTR
static volatile uint8_t *bt_ring;
#else
static volatile uint8_t bt_ring[BT_RING] __attribute__((aligned(4)));
#endif

static uint16_t bt_crc(uint16_t crc, uint8_t b)          /* CRC-16/X-25 step */
{
    crc ^= b;
    for (uint8_t i = 0u; i < 8u; i++)
        crc = (crc & 1u) ? (uint16_t)((crc >> 1) ^ 0x8408u) : (uint16_t)(crc >> 1);
    return crc;
}

static void bt_put(uint8_t b)
{
    for (uint32_t t = 20000u; t && !(U3_SR & 0x80u); t--) {}   /* TXE */
    TX_PUT(b);
}

#ifndef BT_RING_PTR
/* PB10 is only an output while the chip is powered, as in the stock. */
static void bt_pin_tx(bool on)
{
    IRQ_OFF();
    GPIOB_MODER = (GPIOB_MODER & ~0x00300000u) | (on ? 0x00200000u : 0u);
    GPIOB_PUPDR = (GPIOB_PUPDR & ~0x00300000u) | (on ? 0x00100000u : 0u);
    IRQ_ON();
}

#endif

static uint16_t bt_ring_head(void)
{
    return (uint16_t)(BT_RING - DMA_CNDTR1) & (BT_RING - 1u);
}

static bool bt_port_busy(void)      /* a firmware with its own driver */
{
    return (RCC_AHBENR & 1u) && (DMA_CCR1 & 1u);
}

#ifndef BT_RING_PTR
static void bt_port_open(void)
{
    IRQ_OFF();
    RCC_AHBENR  |= 1u;
    RCC_APBENR2 |= 1u;
    RCC_APBENR1 |= BT_USART3;
    RCC_APBRSTR1 |= BT_USART3;
    RCC_APBRSTR1 &= ~BT_USART3;
    GPIOB_AFRH = (GPIOB_AFRH & ~0x0000FF00u) | 0x00004400u;             /* AF4 */
    GPIOB_PUPDR = (GPIOB_PUPDR & ~BT_PINS) | 0x00400000u;       /* PB11 pull-up */
    GPIOB_MODER = (GPIOB_MODER & ~BT_PINS) | 0x00800000u;       /* PB11 AF, PB10 input */
    SYSCFG_CFGR3 = (SYSCFG_CFGR3 & ~0x3Fu) | 0x0Bu;             /* channel 1: USART3 RX */
    IRQ_ON();

    U3_BRR = 417u;                  /* 48 MHz / 115200 */
    U3_CR3 = 0x40u;                 /* DMAR            */
    U3_CR1 = 0x200Cu;               /* UE, TE, RE      */
    DMA_CPAR1  = U3_DR_ADDR;
    DMA_CMAR1  = (uint32_t)(uintptr_t)bt_ring;
    DMA_CNDTR1 = BT_RING;
    DMA_CCR1   = 0x20A1u;           /* EN, CIRC, MINC, bytes, high priority */
}

static void bt_port_close(void)
{
    /* The DMA first: nothing may write to the ring once the app is gone. */
    U3_CR3 = 0u;
    DMA_CCR1 = 0u;
    while (DMA_CCR1 & 1u) {}
    DSB();
    U3_CR1 = 0u;
    IRQ_OFF();
    GPIOB_MODER &= ~BT_PINS;                                    /* inputs */
    GPIOB_PUPDR &= ~BT_PINS;
    RCC_APBENR1 &= ~BT_USART3;
    IRQ_ON();
}

#endif /* BT_RING_PTR */
#endif /* BT_PORT_H */
