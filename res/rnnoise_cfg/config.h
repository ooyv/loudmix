/* RNNoise build config for Loudmix (runtime CPU detection: plain C, SSE4.1 or AVX2) */
#define RNN_ENABLE_X86_RTCD 1
#define CPU_INFO_BY_ASM 1
#define OPUS_X86_MAY_HAVE_SSE4_1 1
#define OPUS_X86_MAY_HAVE_AVX2 1
#define RNNOISE_BUILD 1
