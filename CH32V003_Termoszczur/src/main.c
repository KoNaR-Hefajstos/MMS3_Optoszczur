/*
 * CH32V003 Termoszczur (MMS3 One-Wire HAT)
 *  - PD2 : analog input (ADC channel A3)
 *  - PD5 : LED, PWM duty proportional to PD2 voltage (TIM2 CH4, full remap)
 *  - PC3 : digital input (PC3 has no ADC channel on the CH32V003)
 *  - PD6 : LED, on when PC3 is LOW (light sensor output is low when lit)
 *  - Chainbus SPI slave exposing the measured values:
 *      PC4 = CS (from the bus switch), PC5 = SCK, PC6 = MOSI, PC7 = MISO
 *
 * On this HAT the CH32's I2C pins (PC1/PC2) go to sensor connectors, not to
 * the chainbus; only the chainbus SPI reaches the CH32.
 */

#include "ch32fun.h"
#include <stdint.h>
#include <string.h>

#define PIN_ADC     PD2
#define ADC_CH_PD2  ANALOG_3      // PD2 = A3

#define PIN_PWM     PD5           // TIM2 CH4 with AFIO full remap
#define PIN_IN      PC3
#define PIN_LED     PD6

#define PIN_CS      PC4
#define PIN_SCK     PC5
#define PIN_MOSI    PC6
#define PIN_MISO    PC7

#define PWM_TOP     1023          // matches 10-bit ADC -> duty = adc / 1023
#define VDD_V       3.3f

/* ==========================================================================
 * PWM on PD5
 * ch32fun has no timer/PWM helper, so TIM2 is set up here using ch32fun's
 * register definitions. TIM2 CH4 is mapped to PD5 via AFIO full remap.
 * ========================================================================== */
static void pwm_init( void )
{
	RCC->APB1PCENR |= RCC_APB1Periph_TIM2;
	AFIO->PCFR1 = ( AFIO->PCFR1 & ~AFIO_PCFR1_TIM2_REMAP ) | AFIO_PCFR1_TIM2_REMAP_FULLREMAP;

	// Reset TIM2
	RCC->APB1PRSTR |= RCC_APB1Periph_TIM2;
	RCC->APB1PRSTR &= ~RCC_APB1Periph_TIM2;

	TIM2->PSC    = 0;            // 48 MHz / 1024 ≈ 46.9 kHz PWM
	TIM2->ATRLR  = PWM_TOP;
	TIM2->CHCTLR2 |= TIM_OC4M_2 | TIM_OC4M_1 | TIM_OC4PE;  // CH4: PWM mode 1, preload
	TIM2->CTLR1  |= TIM_ARPE;
	TIM2->CCER   |= TIM_CC4E;    // CH4 output enable, active high
	TIM2->CH4CVR  = 0;
	TIM2->SWEVGR |= TIM_UG;
	TIM2->CTLR1  |= TIM_CEN;
}

/* ==========================================================================
 * SPI slave (read-only)
 *
 * Every transaction (CS low ... CS high) the master clocks in one frame,
 * SPI mode 0, MSB first, up to ~1 MHz. Wait >= 20 us after CS goes low
 * before the first clock (the CH32 arms the SPI in the CS interrupt).
 *
 *   byte 0     0x5A          frame marker
 *   byte 1..4  float32 LE    PD2 voltage [V]
 *   byte 5..6  uint16  LE    PD2 raw 10-bit ADC (0..1023) = PWM value on PD5
 *   byte 7     uint8         bit0 = PC3 logic level (raw pin: 0 = light)
 *   byte 8     uint8         XOR of bytes 0..7
 *
 * MOSI is ignored. Bytes past the frame read as 0xFF.
 *
 * Hardware NSS (PC1) is not usable here, so NSS is software (SSM): a PC4
 * pin interrupt resets and arms SPI1 on CS low and releases MISO on CS high.
 * ch32fun has no SPI-slave helper, so this uses ch32fun's register names.
 * ========================================================================== */
#define FRAME_MARKER  0x5A
#define FRAME_LEN     9

static volatile uint8_t frame_next[FRAME_LEN];   // written by main
static volatile uint8_t frame_tx[FRAME_LEN];     // snapshot for the transaction
static volatile uint8_t tx_index;

static void miso_release( void )
{
	funPinMode( PIN_MISO, GPIO_CFGLR_IN_FLOAT );   // don't drive the shared bus
}

static void spi_arm( void )
{
	// Fresh peripheral every transaction: no stale bytes from a short read
	RCC->APB2PRSTR |= RCC_APB2Periph_SPI1;
	RCC->APB2PRSTR &= ~RCC_APB2Periph_SPI1;

	for( int i = 0; i < FRAME_LEN; i++ ) frame_tx[i] = frame_next[i];
	tx_index = 0;

	// Slave, mode 0, 8 bit, MSB first, software NSS with SSI = 0 (selected)
	SPI1->CTLR1 = SPI_CPHA_1Edge | SPI_CPOL_Low | SPI_Mode_Slave | SPI_DataSize_8b |
	              SPI_Direction_2Lines_FullDuplex | SPI_NSS_Soft;
	SPI1->CTLR2 = SPI_CTLR2_TXEIE;                     // TXE IRQ feeds the frame
	funPinMode( PIN_MISO, GPIO_CFGLR_OUT_10Mhz_AF_PP );
	SPI1->CTLR1 |= CTLR1_SPE_Set;
}

static void spi_disarm( void )
{
	SPI1->CTLR2 = 0;
	SPI1->CTLR1 &= ~CTLR1_SPE_Set;
	miso_release();
}

void SPI1_IRQHandler( void ) __attribute__(( interrupt ));
void SPI1_IRQHandler( void )
{
	if( SPI1->STATR & SPI_STATR_TXE )
	{
		SPI1->DATAR = ( tx_index < FRAME_LEN ) ? frame_tx[tx_index++] : 0xFF;
		if( tx_index >= FRAME_LEN )
			SPI1->CTLR2 &= ~SPI_CTLR2_TXEIE;           // rest is the 0xFF just written
	}
}

// PC4 (CS) both edges
void EXTI7_0_IRQHandler( void ) __attribute__(( interrupt ));
void EXTI7_0_IRQHandler( void )
{
	if( EXTI->INTFR & EXTI_Line4 )
	{
		EXTI->INTFR = EXTI_Line4;
		if( funDigitalRead( PIN_CS ) )
			spi_disarm();
		else
			spi_arm();
	}
}

static void spi_slave_init( void )
{
	RCC->APB2PCENR |= RCC_APB2Periph_SPI1;

	funPinMode( PIN_CS,   GPIO_CFGLR_IN_FLOAT );       // 10k pull-up on the HAT
	funPinMode( PIN_SCK,  GPIO_CFGLR_IN_FLOAT );
	funPinMode( PIN_MOSI, GPIO_CFGLR_IN_FLOAT );
	miso_release();

	// PC4 -> EXTI line 4, both edges
	AFIO->EXTICR = ( AFIO->EXTICR & ~( 3u << ( 2 * 4 ) ) ) | AFIO_EXTICR_EXTI4_PC;
	EXTI->FTENR |= EXTI_FTENR_TR4;
	EXTI->RTENR |= EXTI_RTENR_TR4;
	EXTI->INTENR |= EXTI_INTENR_MR4;

	NVIC_EnableIRQ( SPI1_IRQn );
	NVIC_EnableIRQ( EXTI7_0_IRQn );
}

static void publish_frame( uint16_t pd2_raw, uint8_t pc3 )
{
	uint8_t f[FRAME_LEN];
	float v = pd2_raw * ( VDD_V / PWM_TOP );

	f[0] = FRAME_MARKER;
	memcpy( &f[1], &v, 4 );                   // RISC-V is little-endian
	f[5] = pd2_raw & 0xff;
	f[6] = pd2_raw >> 8;
	f[7] = pc3;
	f[8] = 0;
	for( int i = 0; i < FRAME_LEN - 1; i++ ) f[8] ^= f[i];

	// Keep the CS interrupt from snapshotting a half-updated frame
	__disable_irq();
	for( int i = 0; i < FRAME_LEN; i++ ) frame_next[i] = f[i];
	__enable_irq();
}

int main( void )
{
	SystemInit();
	funGpioInitAll();            // enables AFIO + GPIOA/C/D clocks

	funPinMode( PIN_ADC, GPIO_CFGLR_IN_ANALOG );
	funPinMode( PIN_IN,  GPIO_CFGLR_IN_FLOAT );
	funPinMode( PIN_PWM, GPIO_CFGLR_OUT_10Mhz_AF_PP );
	funPinMode( PIN_LED, GPIO_CFGLR_OUT_2Mhz_PP );

	funAnalogInit();
	pwm_init();
	publish_frame( 0, 0 );
	spi_slave_init();

	while( 1 )
	{
		// PD2 analog -> PD5 PWM duty (preload: takes effect next period)
		uint16_t pd2_raw = funAnalogRead( ADC_CH_PD2 );   // 0..1023
		TIM2->CH4CVR = pd2_raw;

		// PC3 digital -> PD6 LED. The sensor pulls PC3 LOW when lit: LED on = light
		uint8_t pc3 = funDigitalRead( PIN_IN ) ? 1 : 0;
		funDigitalWrite( PIN_LED, pc3 ? FUN_LOW : FUN_HIGH );

		publish_frame( pd2_raw, pc3 );

		Delay_Ms( 1 );
	}
}
