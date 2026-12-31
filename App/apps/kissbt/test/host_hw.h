/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Host build of ../../kisstnc/kisstnc_app.c, Bluetooth build: the registers
 * become an array found by address. SysTick advances 1250 cycles per read. */
#ifndef KISSBT_HOST_HW_H
#define KISSBT_HOST_HW_H
#include <stdint.h>
uint32_t *host_regp(uint32_t a);
uint32_t host_systval(void);
void host_tx(uint8_t b);
#define REG(a)       (*host_regp(a))
#define GPIOB_MODER  REG(0x50000400u)
#define GPIOB_PUPDR  REG(0x5000040Cu)
#define RCC_AHBENR   REG(0x40021038u)
#define RCC_APBENR1  REG(0x4002103Cu)
#define U3_SR        0x80u
#define U3_CR1       REG(0x4000480Cu)
#define DMA_CCR1     REG(0x40020008u)
#define DMA_CNDTR1   REG(0x4002000Cu)
#define DMA_CMAR1    REG(0x40020014u)
#define IRQ_OFF()    ((void)0)
#define IRQ_ON()     ((void)0)
#define DSB()        ((void)0)
#define TX_PUT(b)    host_tx(b)
#define SYST_LOAD    479999u
#define SYST_VAL     host_systval()
#define ADC_SR       2u
#define ADC_CR2      REG(1u)
#define ADC_SMPR3    REG(2u)
#define ADC_SQR3     REG(3u)
#define ADC_DR       2048u
#define GPIOA_MODER  REG(4u)
#define DAC_CR       REG(5u)
#define DAC_SWTRIGR  REG(6u)
#define DAC_DHR12R1  REG(7u)
#endif
