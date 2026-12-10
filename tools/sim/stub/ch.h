/* Minimal ChibiOS / CMSIS stand-ins so firmware headers compile on a PC
   (used by storage_test.c). Not a working RTOS. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef uint32_t systime_t;
typedef int32_t msg_t;
typedef struct thread thread_t;
typedef thread_t *thread_reference_t;
#define TIME_IMMEDIATE 0
#define MS2ST(x) (x)
#define __STATIC_INLINE static inline
#define __ROR(v, s) (((uint32_t)(v) >> (s)) | ((uint32_t)(v) << (32 - (s))))
typedef struct { volatile uint32_t BKP0R, BKP1R, BKP2R, BKP3R, BKP4R, TR, DR, CR, ISR, PRER, WUTR, CALR; } RTC_TypeDef;
extern RTC_TypeDef fake_rtc;
#define RTC (&fake_rtc)
typedef struct { volatile uint32_t MODER, OTYPER, OSPEEDR, PUPDR, IDR, ODR, BSRR, LCKR, AFR[2], BRR; } GPIO_TypeDef;
typedef struct { volatile uint32_t CR1, CR2, SMCR, DIER, SR, EGR, CCMR1, CCMR2, CCER, CNT, PSC, ARR; } TIM_TypeDef;
