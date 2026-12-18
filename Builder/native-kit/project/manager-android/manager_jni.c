#include <jni.h>
#include <stdint.h>
#include <stdlib.h>

int nk2_manager_aot(void *state, uint32_t until);

JNIEXPORT jint JNICALL Java_org_nitrokart2_manager_ManagerActivity_runManager(
        JNIEnv *env, jclass type, jbyteArray bytes, jint until) {
    (void)type;
    const jsize size = 17 * 4 + 0x4000 + 8 * 8;
    if (!bytes || (*env)->GetArrayLength(env, bytes) != size ||
        (until != 0x12f748 && until != 0x12f808 && until != 0x4a18 && until != 0x4a30)) return -1;
    jbyte *state = malloc(size);
    if (!state) return -2;
    (*env)->GetByteArrayRegion(env, bytes, 0, size, state);
    int result = -3;
    if (!(*env)->ExceptionCheck(env)) {
        result = nk2_manager_aot(state, (uint32_t)until);
        (*env)->SetByteArrayRegion(env, bytes, 0, size, state);
    }
    free(state);
    return result;
}
