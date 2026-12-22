/* Words stored to this page reach the QEMU plugin in wiicost.c. */
#pragma once
#include <gctypes.h>
#define MAGIC_REG(off) (*(volatile u32 *)(0xCC00A000u + (off)))
#define REGION_BEGIN(id) (MAGIC_REG(0x00) = (id))
#define REGION_END(id) (MAGIC_REG(0x04) = (id))
#define CHARGE(cycles) (MAGIC_REG(0x10) = (cycles))
#define REC(v) (MAGIC_REG(0x14) = (v))
#define REC_RANGE(p, n) do { MAGIC_REG(0x18) = (u32)(p); MAGIC_REG(0x1C) = (n); } while (0)
#define REC_F(v) do { union { f32 f; u32 u; } r_; r_.f = (v); REC(r_.u); } while (0)
#define REC_COLOR(c) REC((u32)(c).r << 24 | (u32)(c).g << 16 | (u32)(c).b << 8 | (c).a)
