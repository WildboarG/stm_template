#include "lite_rtt.h"
#include <stdarg.h>

#if ((LITE_RTT_LOG_BUF_SIZE & (LITE_RTT_LOG_BUF_SIZE - 1U)) != 0) || \
    ((LITE_RTT_WAVE_BUF_SIZE & (LITE_RTT_WAVE_BUF_SIZE - 1U)) != 0)
#error "RTT buffer sizes must be powers of 2!"
#endif

typedef struct {
    const char *      sName;
    char *            pBuffer;
    uint32_t          SizeOfBuffer;
    volatile uint32_t WrOff;
    volatile uint32_t RdOff;
    uint32_t          Flags;
} SEGGER_RTT_BUFFER_UP_t;

typedef struct {
    char                   acID[16];
    int32_t                MaxNumUpBuffers;
    int32_t                MaxNumDownBuffers;
    SEGGER_RTT_BUFFER_UP_t aUp[2];  // 双上行通道: aUp[0]=日志, aUp[1]=波形
} SEGGER_RTT_CB_t;

static char s_log_buf[LITE_RTT_LOG_BUF_SIZE];
static char s_wave_buf[LITE_RTT_WAVE_BUF_SIZE];

__attribute__((used)) SEGGER_RTT_CB_t _SEGGER_RTT = {
    .acID              = "SEGGER RTT",
    .MaxNumUpBuffers   = 2,
    .MaxNumDownBuffers = 0,
    .aUp = {
        {
            .sName        = "Terminal",
            .pBuffer      = s_log_buf,
            .SizeOfBuffer = LITE_RTT_LOG_BUF_SIZE,
            .WrOff        = 0,
            .RdOff        = 0,
            .Flags        = 0
        },
        {
            .sName        = "Waveform",
            .pBuffer      = s_wave_buf,
            .SizeOfBuffer = LITE_RTT_WAVE_BUF_SIZE,
            .WrOff        = 0,
            .RdOff        = 0,
            .Flags        = 0
        }
    }
};

void LiteRTT_WriteChannel(uint8_t ch, const void *data, uint32_t len) {
    if (ch >= 2U || data == 0 || len == 0U) {
        return;
    }

    SEGGER_RTT_BUFFER_UP_t *pRing = &_SEGGER_RTT.aUp[ch];
    uint32_t buf_size = pRing->SizeOfBuffer;
    uint32_t mask = buf_size - 1U;
    char *buf = pRing->pBuffer;

    uint32_t wr = pRing->WrOff;
    uint32_t rd = pRing->RdOff;

    uint32_t avail = (rd > wr) ? (rd - wr - 1U) : (buf_size - wr + rd - 1U);
    if (len > avail) {
        return;
    }

    const uint8_t *src = (const uint8_t *)data;
    for (uint32_t i = 0; i < len; i++) {
        buf[(wr + i) & mask] = src[i];
    }

    __asm volatile ("dmb" ::: "memory");
    pRing->WrOff = (wr + len) & mask;
}

void LiteRTT_WriteFloats(uint8_t count, ...) {
    if (count == 0U || count > LITE_RTT_MAX_CHANNELS) {
        return;
    }
    uint32_t frame_buf[LITE_RTT_MAX_CHANNELS + 1U];
    float *ch_ptr = (float *)frame_buf;

    va_list args;
    va_start(args, count);
    for (uint8_t i = 0; i < count; i++) {
        ch_ptr[i] = (float)va_arg(args, double);
    }
    va_end(args);

    frame_buf[count] = 0x7F800000UL;
    LiteRTT_WriteChannel(1U, frame_buf, ((uint32_t)count + 1U) * 4U);
}

void LiteRTT_WriteInt16s(uint8_t count, ...) {
    if (count == 0U || count > LITE_RTT_MAX_CHANNELS) {
        return;
    }
    int16_t frame_buf[LITE_RTT_MAX_CHANNELS];
    va_list args;
    va_start(args, count);
    for (uint8_t i = 0; i < count; i++) {
        frame_buf[i] = (int16_t)va_arg(args, int);
    }
    va_end(args);

    LiteRTT_WriteChannel(1U, frame_buf, (uint32_t)count * 2U);
}

void LiteRTT_WriteStr(const char *str) {
    if (str == 0) {
        return;
    }
    uint32_t len = 0;
    while (str[len] != '\0') {
        len++;
    }
    LiteRTT_WriteChannel(0U, str, len);
}

void LiteRTT_WriteInt(int32_t val) {
    char buf[12];
    uint32_t idx = 11;
    uint32_t uval;

    if (val < 0) {
        LiteRTT_WriteChannel(0U, "-", 1);
        uval = (uint32_t)(-(val + 1)) + 1U;
    } else {
        uval = (uint32_t)val;
    }

    do {
        buf[idx--] = (char)('0' + (uval % 10U));
        uval /= 10U;
    } while (uval > 0U);

    LiteRTT_WriteChannel(0U, &buf[idx + 1U], 11U - idx);
}

void LiteRTT_WriteHex(uint32_t val) {
    char buf[10];
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 7; i >= 0; i--) {
        uint8_t nib = (uint8_t)(val & 0x0FU);
        buf[2 + i] = (nib < 10U) ? (char)('0' + nib) : (char)('A' + nib - 10U);
        val >>= 4;
    }
    LiteRTT_WriteChannel(0U, buf, 10U);
}