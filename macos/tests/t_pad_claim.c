#include "../pad_claim.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc == 4 && strcmp(argv[1], "--child") == 0) {
        setenv("S2A_PAD_CLAIM_DIR", argv[2], 1);
        int expect_free = atoi(argv[3]);
        if (s2a_pad_claim_is_available("aa-bb-cc-11-22-33") != expect_free) return 2;
        if (s2a_pad_claim_acquire("aa-bb-cc-11-22-33") != expect_free) return 3;
        s2a_pad_claim_release_all();
        return 0;
    }

    char tmp[] = "/tmp/s2a_pad_claim_test_XXXXXX";
    char *dir = mkdtemp(tmp);
    assert(dir != NULL);
    setenv("S2A_PAD_CLAIM_DIR", dir, 1);

    char out[128];
    s2a_pad_claim_normalize("Bluetooth:AA:BB:CC:11:22:33", out, sizeof(out));
    assert(strcmp(out, "aa-bb-cc-11-22-33") == 0);

    s2a_pad_claim_normalize("gc://AA-BB-CC-11-22-33/pad", out, sizeof(out));
    assert(strcmp(out, "aa-bb-cc-11-22-33") == 0);

    s2a_pad_claim_normalize("Pro Controller (USB) #1!", out, sizeof(out));
    assert(strcmp(out, "procontrollerusb1") == 0);

    // 同一进程内引用计数：两次 acquire 均成功，放一次仍占用，放两次才彻底释放
    assert(s2a_pad_claim_is_available("AA:BB:CC:11:22:33") == 1);
    assert(s2a_pad_claim_acquire("AA:BB:CC:11:22:33") == 1);
    assert(s2a_pad_claim_acquire("aa-bb-cc-11-22-33") == 1);
    assert(s2a_pad_claim_is_available("aa-bb-cc-11-22-33") == 1);

    // 跨进程排他（独立 exec 出的新进程，不共享文件描述符与内存表）：探测与尝试认领必须失败
    for (int round = 0; round < 3; round++) {
        if (round == 1) s2a_pad_claim_release("aa-bb-cc-11-22-33");   // refcount: 2 -> 1，仍被父进程占用
        if (round == 2) s2a_pad_claim_release("aa-bb-cc-11-22-33");   // refcount: 1 -> 0，彻底释放
        const char *expect = (round < 2) ? "0" : "1";
        pid_t pid = fork();
        assert(pid >= 0);
        if (pid == 0) {
            execl(argv[0], argv[0], "--child", dir, expect, (char *)NULL);
            _exit(99);
        }
        int status = 0;
        assert(waitpid(pid, &status, 0) == pid);
        assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }

    // release_all 清理后可重新认领
    assert(s2a_pad_claim_acquire("pad-name-0") == 1);
    s2a_pad_claim_release_all();
    assert(s2a_pad_claim_is_available("pad-name-0") == 1);

    printf("t_pad_claim: ok\n");
    return 0;
}
