#include "serial_dma_ring.h"

static HAL_StatusTypeDef SerialDmaRing_GetWriteIndex(const SerialDmaRing_t *ring,
                                                     uint16_t *write_index)
{
    uint32_t remaining;

    if (ring == NULL || write_index == NULL || ring->uart == NULL ||
        ring->uart->hdmarx == NULL || ring->capacity == 0U) {
        return HAL_ERROR;
    }

    remaining = __HAL_DMA_GET_COUNTER(ring->uart->hdmarx);
    if (remaining > ring->capacity) {
        return HAL_ERROR;
    }

    *write_index = (uint16_t)((ring->capacity - remaining) % ring->capacity);
    return HAL_OK;
}

HAL_StatusTypeDef SerialDmaRing_Start(SerialDmaRing_t *ring,
                                      UART_HandleTypeDef *uart,
                                      uint8_t *buffer,
                                      uint16_t capacity,
                                      SerialDmaRing_ByteCallback on_byte,
                                      void *context)
{
    HAL_StatusTypeDef status;

    if (ring == NULL || uart == NULL || uart->hdmarx == NULL ||
        buffer == NULL || capacity < 2U || on_byte == NULL ||
        uart->hdmarx->Init.Mode != DMA_CIRCULAR) {
        return HAL_ERROR;
    }

    ring->uart = uart;
    ring->buffer = buffer;
    ring->capacity = capacity;
    ring->read_index = 0U;
    ring->on_byte = on_byte;
    ring->context = context;
    ring->started = 0U;

    status = HAL_UART_Receive_DMA(uart, buffer, capacity);
    if (status != HAL_OK) {
        return status;
    }

    ring->started = 1U; 
    return HAL_OK;
}

HAL_StatusTypeDef SerialDmaRing_Poll(SerialDmaRing_t *ring,
                                     uint16_t *consumed)
{
    uint16_t write_index;
    uint16_t count = 0U;

    if (consumed == NULL) {
        return HAL_ERROR;
    }
    *consumed = 0U;

    if (ring == NULL || ring->started == 0U || ring->buffer == NULL ||
        ring->on_byte == NULL || ring->capacity == 0U) {
        return HAL_ERROR;
    }

    if (SerialDmaRing_GetWriteIndex(ring, &write_index) != HAL_OK) {
        return HAL_ERROR;
    }

    while (ring->read_index != write_index) {
        uint8_t byte = ring->buffer[ring->read_index];

        ring->read_index++;
        if (ring->read_index >= ring->capacity) {
            ring->read_index = 0U;
        }
        count++;
        ring->on_byte(ring->context, byte);

        if (SerialDmaRing_GetWriteIndex(ring, &write_index) != HAL_OK) {
            *consumed = count;
            return HAL_ERROR;
        }
    }

    *consumed = count;
    return HAL_OK;
}

HAL_StatusTypeDef SerialDmaRing_Recover(SerialDmaRing_t *ring)
{
    HAL_StatusTypeDef status;
    uint16_t write_index;

    if (ring == NULL || ring->started == 0U || ring->uart == NULL ||
        ring->buffer == NULL || ring->capacity == 0U) {
        return HAL_ERROR;
    }

    if (ring->uart->RxState == HAL_UART_STATE_BUSY_RX) {
        if (SerialDmaRing_GetWriteIndex(ring, &write_index) != HAL_OK) {
            return HAL_ERROR;
        }
        ring->read_index = write_index;
        return HAL_OK;
    }

    ring->read_index = 0U;
    ring->started = 0U;
    status = HAL_UART_Receive_DMA(ring->uart, ring->buffer, ring->capacity);
    if (status != HAL_OK) {
        return status;
    }

    ring->started = 1U;
    return HAL_OK;
}
