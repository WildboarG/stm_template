#ifndef SERIAL_DMA_RING_H
#define SERIAL_DMA_RING_H

#include "stm32f0xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*SerialDmaRing_ByteCallback)(void *context, uint8_t byte);

typedef struct {
    UART_HandleTypeDef *uart;
    uint8_t *buffer;
    uint16_t capacity;
    uint16_t read_index;
    SerialDmaRing_ByteCallback on_byte;
    void *context;
    uint8_t started;
} SerialDmaRing_t;

/**
 * Start circular DMA reception.
 *
 * The UART RX DMA must already be initialized and configured in circular mode.
 * The buffer must remain valid for the lifetime of the reception.
 */
HAL_StatusTypeDef SerialDmaRing_Start(SerialDmaRing_t *ring,
                                      UART_HandleTypeDef *uart,
                                      uint8_t *buffer,
                                      uint16_t capacity,
                                      SerialDmaRing_ByteCallback on_byte,
                                      void *context);

/**
 * Consume all bytes currently visible in the DMA buffer.
 * Call regularly from the main loop, not from an interrupt.
 */
HAL_StatusTypeDef SerialDmaRing_Poll(SerialDmaRing_t *ring,
                                     uint16_t *consumed);

/**
 * Recover after HAL_UART_ErrorCallback.
 * Active DMA is kept running and already-buffered bytes are discarded.
 * A stopped reception is started again from the beginning of the buffer.
 */
HAL_StatusTypeDef SerialDmaRing_Recover(SerialDmaRing_t *ring);

#ifdef __cplusplus
}
#endif

#endif
