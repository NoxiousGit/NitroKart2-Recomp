#include <jni.h>
#include <stddef.h>
#include <stdint.h>

int32_t fixture_step(uint32_t pc, uint32_t address, uint32_t value, uint32_t *out);

#define LENGTH(array) (sizeof(array) / sizeof((array)[0]))

JNIEXPORT jint JNICALL Java_org_nitrokart2_recomp_MainActivity_runNativeSelfTest(
    JNIEnv *env, jclass owner) {
    (void)env;
    (void)owner;
    const uint32_t addresses[] = {0, 255, 256, 257, 258, 259, 260, UINT32_MAX};
    const uint32_t pcs[] = {0, 15, 16, 17, 18, 19, 20, UINT32_C(0x80000010), UINT32_MAX};
    const uint32_t values[] = {0, 9, UINT32_C(0x7fffffff), UINT32_C(0xfffffff0), UINT32_MAX};
    const uint32_t sentinel = UINT32_C(0xdeadbeef);
    int count = 0;

    for (size_t p = 0; p < LENGTH(pcs); ++p) {
        for (size_t a = 0; a < LENGTH(addresses); ++a) {
            for (size_t v = 0; v < LENGTH(values); ++v) {
                uint32_t address = addresses[a];
                uint32_t out = sentinel;
                uint32_t expected = sentinel;
                int expected_status = 0;

                if (pcs[p] == 16 && address >= 256 && address <= 259) {
                    expected = values[v] + ((UINT32_C(0x12345678) >> (8 * (address - 256))) & 255);
                    expected_status = 1;
                } else if (pcs[p] == 18) {
                    expected = values[v] ^ 90;
                    expected_status = 1;
                }
                ++count;
                if (fixture_step(pcs[p], address, values[v], &out) != expected_status || out != expected) {
                    return -count;
                }
            }
        }
    }
    return count;
}
