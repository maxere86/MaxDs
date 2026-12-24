// Une el juego inalámbrico por Wi-Fi (cores/melonds_libretro/lan_mp.cpp, el mismo que en Windows) con el núcleo
// (local_mp.h) y con Kotlin (Cerca.kt). En el móvil la partida se crea antes de encender el juego y dura más que él.
#include "lan_mp.h"
#include "local_mp.h"

#include <jni.h>

namespace LocalMP {

bool init(int) { return Lan::ready(); }
void shutdown() { Lan::end(); }
int player() { return Lan::player(); }
void begin() { Lan::begin(); }
void end() { Lan::end(); }
void new_frame() { Lan::new_frame(); }
int send_packet(uint8_t* data, int len, uint64_t ts) { return Lan::send_packet(data, len, ts); }
int recv_packet(uint8_t* data, uint64_t* ts) { return Lan::recv_packet(data, ts); }
int send_cmd(uint8_t* data, int len, uint64_t ts) { return Lan::send_cmd(data, len, ts); }
int send_reply(uint8_t* data, int len, uint64_t ts, uint16_t aid) { return Lan::send_reply(data, len, ts, aid); }
int send_ack(uint8_t* data, int len, uint64_t ts) { return Lan::send_ack(data, len, ts); }
int recv_host_packet(uint8_t* data, uint64_t* ts) { return Lan::recv_host_packet(data, ts); }
uint16_t recv_replies(uint8_t* data, uint64_t ts, uint16_t aidmask) { return Lan::recv_replies(data, ts, aidmask); }

} // namespace LocalMP

#define JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_io_github_maxere86_larpds_Cerca_##name

namespace {
std::string str(JNIEnv* env, jbyteArray a) {
    std::string s(size_t(env->GetArrayLength(a)), '\0');
    env->GetByteArrayRegion(a, 0, jsize(s.size()), reinterpret_cast<jbyte*>(s.data()));
    return s;
}
jbyteArray bytes(JNIEnv* env, const std::string& s) {
    jbyteArray a = env->NewByteArray(jsize(s.size()));
    env->SetByteArrayRegion(a, 0, jsize(s.size()), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}
} // namespace

JNI(jboolean, crear)(JNIEnv* env, jobject, jlong network, jbyteArray name, jbyteArray game) { return Lan::create(network, str(env, name), str(env, game)); }
JNI(jboolean, buscar)(JNIEnv*, jobject, jlong network) { return Lan::search(network); }
JNI(jboolean, unirse)(JNIEnv* env, jobject, jlong network, jbyteArray address, jbyteArray name) { return Lan::join(network, str(env, address), str(env, name)); }
JNI(void, cerrar)(JNIEnv*, jobject) { Lan::leave(); }
JNI(jbyteArray, partidas)(JNIEnv* env, jobject) { return bytes(env, Lan::games()); }
JNI(jbyteArray, estado)(JNIEnv* env, jobject) { return bytes(env, Lan::status()); }
