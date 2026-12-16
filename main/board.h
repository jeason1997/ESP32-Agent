#pragma once
// 板型配置只描述接线。USB、Flash 和未引出的引脚不参与分配。
#define BOARD_PINS "0-10,20,21"
#define BOARD_MASK (0x7ffu | (3u<<20))
#define BOARD_WIRING "C3 SuperMini 板载灯 GPIO8 低亮高灭，BOOT GPIO9 只读，2/8/9 为启动配置脚。"
#define BOARD_INPUT_ONLY (1u<<9)
