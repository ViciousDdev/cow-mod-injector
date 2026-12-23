/**
 * C++ Native Mod Implementation for Android-Mod-Inject / LGL Mod Menu
 * Based on dump.cs RVAs:
 * - Camera.get_main: 0x1C5C8CC
 * - Camera.WorldToScreenPoint: 0x1C5C2DC
 * - Player.GetBoundingBoxList: 0x160619c
 */

#include <jni.h>
#include <android/log.h>
#include <sys/system_properties.h>
#include <dlfcn.h>
#include <pthread.h>
#include <unistd.h>

#define TAG "COW_ESP_MOD"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

// Endereço base da libil2cpp.so
uintptr_t il2cpp_base = 0;

// RVAs extraídos do dump.cs
const uintptr_t RVA_CAMERA_GET_MAIN      = 0x1C5C8CC;
const uintptr_t RVA_WORLD_TO_SCREEN      = 0x1C5C2DC;
const uintptr_t RVA_GET_BOUNDING_BOX     = 0x160619c;

// Definição dos protótipos de função
typedef void* (*t_GetMain)();
typedef void* (*t_GetBoundingBoxList)(void* thiz);

t_GetMain o_GetMain = nullptr;
t_GetBoundingBoxList o_GetBoundingBoxList = nullptr;

// Exemplo de função Hook para GetBoundingBoxList
void* hk_GetBoundingBoxList(void* thiz) {
    if (thiz != nullptr) {
        LOGI("[ESP] GetBoundingBoxList interceptado no Player: %p", thiz);
    }
    // Retorna a execução original
    return o_GetBoundingBoxList(thiz);
}

// Thread principal que aguarda o carregamento do jogo e calcula os endereços reais
void* init_thread(void*) {
    LOGI("[ESP] Aguardando libil2cpp.so...");

    while (il2cpp_base == 0) {
        il2cpp_base = (uintptr_t)dlopen("libil2cpp.so", RTLD_NOLOAD);
        if (il2cpp_base == 0) {
            usleep(500000); // Tenta novamente a cada 500ms
        }
    }

    LOGI("[ESP] libil2cpp.so encontrada em: %p", (void*)il2cpp_base);

    uintptr_t addr_get_main = il2cpp_base + RVA_CAMERA_GET_MAIN;
    uintptr_t addr_world_to_screen = il2cpp_base + RVA_WORLD_TO_SCREEN;
    uintptr_t addr_get_bounding_box = il2cpp_base + RVA_GET_BOUNDING_BOX;

    LOGI("[ESP] Camera::get_main -> %p", (void*)addr_get_main);
    LOGI("[ESP] Camera::WorldToScreenPoint -> %p", (void*)addr_world_to_screen);
    LOGI("[ESP] Player::GetBoundingBoxList -> %p", (void*)addr_get_bounding_box);

    o_GetMain = (t_GetMain)addr_get_main;
    o_GetBoundingBoxList = (t_GetBoundingBoxList)addr_get_bounding_box;

    // Se estiver usando DobbyHook ou And64InlineHook no projeto Android-Mod-Inject, você ativaria o hook aqui:
    // DobbyHook((void*)addr_get_bounding_box, (void*)hk_GetBoundingBoxList, (void**)&o_GetBoundingBoxList);

    LOGI("[ESP] Offsets e ponteiros configurados com sucesso!");
    return NULL;
}

// Construtor executado automaticamente ao injetar a lib .so
__attribute__((constructor)) void entry() {
    pthread_t thread;
    pthread_create(&thread, NULL, init_thread, NULL);
}
