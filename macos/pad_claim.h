#ifndef S2A_PAD_CLAIM_H
#define S2A_PAD_CLAIM_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// 将手柄标识（蓝牙 MAC、序列号、deviceHash 或名称）规整为跨进程锁键。
// 若字符串内含 6 字节 MAC（xx:xx:xx:xx:xx:xx / xx-xx-xx-xx-xx-xx），统一提取为小写横杠 MAC，
// 保证 GCController identifier 与 IOHIDDevice kIOHIDSerialNumberKey 生成同一把锁键。
void s2a_pad_claim_normalize(const char *raw, char *out, size_t out_sz);

// 为当前进程认领一只物理手柄（进程内引用计数 + 跨进程非阻塞 flock）。
// 成功返回 1（新上锁或本进程已持有且 refcount+1）；已被其他游戏进程占用或键无效返回 0。
int s2a_pad_claim_acquire(const char *key);

// 探测一只物理手柄是否可用：本进程已持有或非阻塞试锁成功（试完立即释放）返回 1；被其他进程占用返回 0。
int s2a_pad_claim_is_available(const char *key);

// 释放当前进程对该手柄的一次认领；引用计数归零时解锁并关闭文件描述符。
void s2a_pad_claim_release(const char *key);

// 释放当前进程持有的全部手柄锁（进程退出或干净关闭时调用）。
void s2a_pad_claim_release_all(void);

#ifdef __cplusplus
}
#endif

#endif
