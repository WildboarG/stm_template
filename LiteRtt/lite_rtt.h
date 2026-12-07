#ifndef LITE_RTT_H
#define LITE_RTT_H

#include <stdint.h>

/* ==================== 极简双通道配置区 ==================== */
#define LITE_RTT_LOG_BUF_SIZE   512U    // Channel 0 日志缓冲区大小 (必须为 2 的幂)
#define LITE_RTT_WAVE_BUF_SIZE  4096U   // Channel 1 波形缓冲区大小 (必须为 2 的幂)
#define LITE_RTT_MAX_CHANNELS   8U      // 单帧最大波形通道数
/* ========================================================= */

#ifdef __cplusplus
extern "C" {
#endif

/* 底层指定通道写入 (ch=0 日志, ch=1 波形) */
void LiteRTT_WriteChannel(uint8_t ch, const void *data, uint32_t len);

/* 波形输出接口 (自动走 Channel 1) */
void LiteRTT_WriteFloats(uint8_t count, ...);
void LiteRTT_WriteInt16s(uint8_t count, ...);

/* 轻量日志输出接口 (自动走 Channel 0，零 stdio 依赖) */
void LiteRTT_WriteStr(const char *str);
void LiteRTT_WriteInt(int32_t val);
void LiteRTT_WriteHex(uint32_t val);

/* 1~8 路浮点波形宏 (VOFA+ JustFloat 格式) */
#define _LITE_RTT_NARGS_IMPL(_1,_2,_3,_4,_5,_6,_7,_8,N,...) N
#define _LITE_RTT_NARGS(...) _LITE_RTT_NARGS_IMPL(__VA_ARGS__,8,7,6,5,4,3,2,1,0)

#define _LITE_RTT_CAST_1(a)          (double)(a)
#define _LITE_RTT_CAST_2(a,...)      (double)(a), _LITE_RTT_CAST_1(__VA_ARGS__)
#define _LITE_RTT_CAST_3(a,...)      (double)(a), _LITE_RTT_CAST_2(__VA_ARGS__)
#define _LITE_RTT_CAST_4(a,...)      (double)(a), _LITE_RTT_CAST_3(__VA_ARGS__)
#define _LITE_RTT_CAST_5(a,...)      (double)(a), _LITE_RTT_CAST_4(__VA_ARGS__)
#define _LITE_RTT_CAST_6(a,...)      (double)(a), _LITE_RTT_CAST_5(__VA_ARGS__)
#define _LITE_RTT_CAST_7(a,...)      (double)(a), _LITE_RTT_CAST_6(__VA_ARGS__)
#define _LITE_RTT_CAST_8(a,...)      (double)(a), _LITE_RTT_CAST_7(__VA_ARGS__)

#define _LITE_RTT_EXPAND(x) x
#define _LITE_RTT_DISPATCH(N, ...) _LITE_RTT_EXPAND(_LITE_RTT_CAST_##N(__VA_ARGS__))
#define _LITE_RTT_WAVE_HELPER(N, ...) LiteRTT_WriteFloats(N, _LITE_RTT_DISPATCH(N, __VA_ARGS__))
#define LiteRTT_WriteWave(...) _LITE_RTT_WAVE_HELPER(_LITE_RTT_NARGS(__VA_ARGS__), __VA_ARGS__)

/* 1~8 路 int16_t 定点波形宏 */
#define _LITE_RTT_I16_1(a)          (int)(a)
#define _LITE_RTT_I16_2(a,...)      (int)(a), _LITE_RTT_I16_1(__VA_ARGS__)
#define _LITE_RTT_I16_3(a,...)      (int)(a), _LITE_RTT_I16_2(__VA_ARGS__)
#define _LITE_RTT_I16_4(a,...)      (int)(a), _LITE_RTT_I16_3(__VA_ARGS__)
#define _LITE_RTT_I16_5(a,...)      (int)(a), _LITE_RTT_I16_4(__VA_ARGS__)
#define _LITE_RTT_I16_6(a,...)      (int)(a), _LITE_RTT_I16_5(__VA_ARGS__)
#define _LITE_RTT_I16_7(a,...)      (int)(a), _LITE_RTT_I16_6(__VA_ARGS__)
#define _LITE_RTT_I16_8(a,...)      (int)(a), _LITE_RTT_I16_7(__VA_ARGS__)

#define _LITE_RTT_I16_DISPATCH(N, ...) _LITE_RTT_EXPAND(_LITE_RTT_I16_##N(__VA_ARGS__))
#define _LITE_RTT_I16_HELPER(N, ...) LiteRTT_WriteInt16s(N, _LITE_RTT_I16_DISPATCH(N, __VA_ARGS__))
#define LiteRTT_WriteI16(...) _LITE_RTT_I16_HELPER(_LITE_RTT_NARGS(__VA_ARGS__), __VA_ARGS__)

#ifdef __cplusplus
}
#endif

#endif /* LITE_RTT_H */