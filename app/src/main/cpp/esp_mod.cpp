/**
 * libespmod.so - biblioteca injetada no processo do jogo.
 *
 * Responsabilidades:
 *  - aguardar libil2cpp.so e calcular os enderecos base + RVA do dump.cs;
 *  - localizar a Activity atual do jogo via JNI;
 *  - carregar a classe InGameMenu do APK do injetor via DexClassLoader;
 *  - exibir o menu flutuante dentro da janela do jogo.
 */

#include <jni.h>
#include <android/log.h>
#include <dlfcn.h>
#include <pthread.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dirent.h>
#include <sys/stat.h>

#define TAG "COW_MOD"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

static JavaVM* g_vm = nullptr;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static bool g_options[8] = {false, false, false, false, false, false, false, false};
static bool g_menu_shown = false;

static const uintptr_t RVA_CAMERA_GET_MAIN  = 0x1C5C8CC;
static const uintptr_t RVA_WORLD_TO_SCREEN  = 0x1C5C2DC;
static const uintptr_t RVA_GET_BOUNDING_BOX = 0x160619c;

/* ---------- opcoes chamadas pelo InGameMenu.java ---------- */

static void JNICALL nativeSetOption(JNIEnv*, jclass, jint id, jboolean value) {
    if (id >= 0 && id < 8) {
        g_options[id] = (value == JNI_TRUE);
        LOGI("InGameMenu: opcao %d = %s", id, g_options[id] ? "ON" : "OFF");
    }
}

static jboolean JNICALL nativeGetOption(JNIEnv*, jclass, jint id) {
    if (id >= 0 && id < 8) {
        return g_options[id] ? JNI_TRUE : JNI_FALSE;
    }
    return JNI_FALSE;
}

static void JNICALL nativeLog(JNIEnv* env, jclass, jstring msg) {
    if (!msg) return;
    const char* utf = env->GetStringUTFChars(msg, nullptr);
    if (utf) {
        LOGI("InGameMenu: %s", utf);
        env->ReleaseStringUTFChars(msg, utf);
    }
}

static JNINativeMethod g_menuMethods[] = {
    {(char*)"nativeSetOption", (char*)"(IZ)V", (void*)nativeSetOption},
    {(char*)"nativeGetOption", (char*)"(I)Z", (void*)nativeGetOption},
    {(char*)"nativeLog", (char*)"(Ljava/lang/String;)V", (void*)nativeLog},
};

/* ---------- utilitarios ---------- */

static uintptr_t find_module_base(const char* name) {
    FILE* fp = fopen("/proc/self/maps", "r");
    if (!fp) return 0;
    char line[1024];
    uintptr_t best = 0;
    while (fgets(line, sizeof(line), fp)) {
        unsigned long start = 0, end = 0, offset = 0;
        char perms[8] = {0};
        char path[512] = {0};
        int n = sscanf(line, "%lx-%lx %7s %lx %*s %*s %511[^\n]",
                       &start, &end, perms, &offset, path);
        if (n < 5) continue;
        if (!strstr(path, name)) continue;
        uintptr_t base = (uintptr_t)start - (uintptr_t)offset;
        if (best == 0 || base < best) best = base;
    }
    fclose(fp);
    return best;
}

static bool file_exists(const char* path) {
    return path && path[0] && access(path, R_OK) == 0;
}

static bool check_apk_file(const char* path, char* out, size_t outSize) {
    if (access(path, R_OK) != 0) return false;
    strncpy(out, path, outSize - 1);
    out[outSize - 1] = '\0';
    return true;
}

static bool find_apk_in_pkg_dir(const char* pkgDir, char* out, size_t outSize) {
    DIR* d = opendir(pkgDir);
    if (!d) return false;
    struct dirent* ent;
    bool found = false;
    while ((ent = readdir(d)) != nullptr) {
        if (strncmp(ent->d_name, "com.mod.injector", 16) != 0) continue;
        char path[768];
        snprintf(path, sizeof(path), "%s/%s/base.apk", pkgDir, ent->d_name);
        if (check_apk_file(path, out, outSize)) {
            found = true;
            break;
        }
    }
    closedir(d);
    return found;
}

static bool scan_data_app_for_apk(char* out, size_t outSize) {
    DIR* d = opendir("/data/app");
    if (!d) return false;
    struct dirent* ent;
    bool found = false;
    while ((ent = readdir(d)) != nullptr) {
        if (ent->d_name[0] == '.') continue;
        if (strncmp(ent->d_name, "com.mod.injector", 16) == 0) {
            char path[768];
            snprintf(path, sizeof(path), "/data/app/%s/base.apk", ent->d_name);
            if (check_apk_file(path, out, outSize)) {
                found = true;
                break;
            }
        } else if (strncmp(ent->d_name, "~~", 2) == 0) {
            char sub[512];
            snprintf(sub, sizeof(sub), "/data/app/%s", ent->d_name);
            if (find_apk_in_pkg_dir(sub, out, outSize)) {
                found = true;
                break;
            }
        }
    }
    closedir(d);
    return found;
}

static bool get_apk_path(char* out, size_t outSize) {
    const char* cfg = "/data/local/tmp/cow_mod_apk_path";
    FILE* fp = fopen(cfg, "r");
    if (fp) {
        if (fgets(out, (int)outSize, fp)) {
            size_t len = strlen(out);
            while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r')) {
                out[--len] = '\0';
            }
            fclose(fp);
            if (file_exists(out)) return true;
        } else {
            fclose(fp);
        }
    }
    return scan_data_app_for_apk(out, outSize);
}

static bool ensure_vm_and_env(JNIEnv** outEnv, bool* didAttach) {
    *didAttach = false;
    if (!g_vm) {
        typedef jint (*t_GetVMs)(JavaVM**, jsize, jsize*);
        t_GetVMs fn = (t_GetVMs)dlsym(RTLD_DEFAULT, "JNI_GetCreatedJavaVMs");
        if (!fn) {
            void* h = dlopen("libnativehelper.so", RTLD_NOW);
            if (!h) h = dlopen("libart.so", RTLD_NOW);
            if (h) fn = (t_GetVMs)dlsym(h, "JNI_GetCreatedJavaVMs");
        }
        if (!fn) {
            LOGE("JNI_GetCreatedJavaVMs nao encontrado");
            return false;
        }
        JavaVM* vm = nullptr;
        jsize n = 0;
        if (fn(&vm, 1, &n) != JNI_OK || !vm || n == 0) {
            return false;
        }
        g_vm = vm;
    }

    JNIEnv* env = nullptr;
    jint r = g_vm->GetEnv((void**)&env, JNI_VERSION_1_6);
    if (r == JNI_EDETACHED) {
        if (g_vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
            return false;
        }
        *didAttach = true;
    } else if (r != JNI_OK) {
        return false;
    }
    *outEnv = env;
    return env != nullptr;
}

static jobject getFieldObject(JNIEnv* env, jobject obj, const char* name) {
    jclass cls = env->GetObjectClass(obj);
    jclass classCls = env->FindClass("java/lang/Class");
    if (!cls || !classCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    jmethodID getDeclaredField = env->GetMethodID(
            classCls, "getDeclaredField", "(Ljava/lang/String;)Ljava/lang/reflect/Field;");
    if (!getDeclaredField) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    jstring jname = env->NewStringUTF(name);
    jobject field = env->CallObjectMethod(cls, getDeclaredField, jname);
    env->DeleteLocalRef(jname);
    if (env->ExceptionCheck() || !field) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    jclass fieldCls = env->FindClass("java/lang/reflect/Field");
    if (!fieldCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    jmethodID setAccessible = env->GetMethodID(fieldCls, "setAccessible", "(Z)V");
    env->CallVoidMethod(field, setAccessible, JNI_TRUE);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return nullptr;
    }
    jmethodID get = env->GetMethodID(fieldCls, "get", "(Ljava/lang/Object;)Ljava/lang/Object;");
    jobject value = env->CallObjectMethod(field, get, obj);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return nullptr;
    }
    return value;
}

static jobject get_unity_activity_from_loader(JNIEnv* env, jobject loader) {
    if (!loader) return nullptr;
    jclass loaderCls = env->FindClass("java/lang/ClassLoader");
    if (!loaderCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    jmethodID loadClass = env->GetMethodID(
            loaderCls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    if (!loadClass) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    jstring name = env->NewStringUTF("com.unity3d.player.UnityPlayer");
    jclass unityCls = (jclass)env->CallObjectMethod(loader, loadClass, name);
    if (env->ExceptionCheck() || !unityCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    jfieldID field = env->GetStaticFieldID(
            unityCls, "currentActivity", "Landroid/app/Activity;");
    if (!field || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    jobject activity = env->GetStaticObjectField(unityCls, field);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return nullptr;
    }
    return activity;
}

static jobject find_current_activity(JNIEnv* env) {
    env->PushLocalFrame(64);
    jobject result = nullptr;

    // Caminho preferido em jogos Unity: UnityPlayer.currentActivity.
    jclass unityCls = env->FindClass("com/unity3d/player/UnityPlayer");
    if (unityCls && !env->ExceptionCheck()) {
        jfieldID currentActivityField = env->GetStaticFieldID(
                unityCls, "currentActivity", "Landroid/app/Activity;");
        if (currentActivityField && !env->ExceptionCheck()) {
            jobject activity = env->GetStaticObjectField(unityCls, currentActivityField);
            if (activity) {
                return env->PopLocalFrame(activity);
            }
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    jclass at = env->FindClass("android/app/ActivityThread");
    if (at) {
        jmethodID current = env->GetStaticMethodID(
                at, "currentActivityThread", "()Landroid/app/ActivityThread;");
        if (current) {
            jobject thread = env->CallStaticObjectMethod(at, current);
            if (thread && !env->ExceptionCheck()) {
                // Tenta obter o ClassLoader do app via Application e acessar UnityPlayer.
                jobject application = nullptr;
                jfieldID appField = env->GetFieldID(
                        at, "mInitialApplication", "Landroid/app/Application;");
                if (appField && !env->ExceptionCheck()) {
                    application = env->GetObjectField(thread, appField);
                } else if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                }
                if (!application) {
                    jmethodID getApplication = env->GetMethodID(
                            at, "getApplication", "()Landroid/app/Application;");
                    if (getApplication && !env->ExceptionCheck()) {
                        application = env->CallObjectMethod(thread, getApplication);
                    }
                    if (env->ExceptionCheck()) env->ExceptionClear();
                }
                if (application) {
                    jclass appCls = env->GetObjectClass(application);
                    jmethodID getClassLoader = env->GetMethodID(
                            appCls, "getClassLoader", "()Ljava/lang/ClassLoader;");
                    if (getClassLoader && !env->ExceptionCheck()) {
                        jobject loader = env->CallObjectMethod(application, getClassLoader);
                        if (loader && !env->ExceptionCheck()) {
                            jobject unityActivity = get_unity_activity_from_loader(env, loader);
                            if (unityActivity) {
                                return env->PopLocalFrame(unityActivity);
                            }
                        } else if (env->ExceptionCheck()) {
                            env->ExceptionClear();
                        }
                    } else if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                    }
                }

                jobject activities = nullptr;
                jfieldID actsField = env->GetFieldID(
                        at, "mActivities", "Landroid/util/ArrayMap;");
                if (actsField && !env->ExceptionCheck()) {
                    activities = env->GetObjectField(thread, actsField);
                } else {
                    if (env->ExceptionCheck()) env->ExceptionClear();
                    jfieldID altField = env->GetFieldID(at, "mActivities", "Ljava/util/Map;");
                    if (altField && !env->ExceptionCheck()) {
                        activities = env->GetObjectField(thread, altField);
                    } else if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                    }
                }
                if (!activities) {
                    activities = getFieldObject(env, thread, "mActivities");
                }
                if (activities) {
                    jclass mapCls = env->FindClass("java/util/Map");
                    jmethodID values = env->GetMethodID(
                            mapCls, "values", "()Ljava/util/Collection;");
                    jobject collection = env->CallObjectMethod(activities, values);
                    if (collection && !env->ExceptionCheck()) {
                        jclass collCls = env->FindClass("java/util/Collection");
                        jmethodID iterator = env->GetMethodID(
                                collCls, "iterator", "()Ljava/util/Iterator;");
                        jobject it = env->CallObjectMethod(collection, iterator);
                        if (it && !env->ExceptionCheck()) {
                            jclass itCls = env->FindClass("java/util/Iterator");
                            jmethodID hasNext = env->GetMethodID(itCls, "hasNext", "()Z");
                            jmethodID next = env->GetMethodID(
                                    itCls, "next", "()Ljava/lang/Object;");
                            while (env->CallBooleanMethod(it, hasNext)) {
                                if (env->ExceptionCheck()) {
                                    env->ExceptionClear();
                                    break;
                                }
                                jobject record = env->CallObjectMethod(it, next);
                                if (!record) continue;
                                jobject activity = nullptr;
                                jclass recCls = env->GetObjectClass(record);
                                jfieldID actField = env->GetFieldID(
                                        recCls, "activity", "Landroid/app/Activity;");
                                if (actField && !env->ExceptionCheck()) {
                                    activity = env->GetObjectField(record, actField);
                                } else if (env->ExceptionCheck()) {
                                    env->ExceptionClear();
                                }
                                if (!activity) {
                                    activity = getFieldObject(env, record, "activity");
                                }
                                if (activity) {
                                    result = env->PopLocalFrame(activity);
                                    return result;
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->PopLocalFrame(nullptr);
    return nullptr;
}

static bool show_menu(JNIEnv* env, jobject activity) {
    env->PushLocalFrame(64);
    bool ok = false;
    char apkPath[512] = {0};

    if (!get_apk_path(apkPath, sizeof(apkPath))) {
        LOGE("APK do injetor nao encontrado");
        env->PopLocalFrame(nullptr);
        return false;
    }
    LOGI("APK do injetor: %s", apkPath);

    jclass actCls = env->GetObjectClass(activity);
    jmethodID getCacheDir = env->GetMethodID(actCls, "getCacheDir", "()Ljava/io/File;");
    jobject cacheDir = getCacheDir ? env->CallObjectMethod(activity, getCacheDir) : nullptr;
    jstring optDir = nullptr;
    if (cacheDir && !env->ExceptionCheck()) {
        jclass fileCls = env->FindClass("java/io/File");
        jmethodID getAbsolutePath = env->GetMethodID(
                fileCls, "getAbsolutePath", "()Ljava/lang/String;");
        optDir = (jstring)env->CallObjectMethod(cacheDir, getAbsolutePath);
    }
    if (env->ExceptionCheck() || !optDir) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        LOGE("Nao foi possivel obter cacheDir da Activity");
        env->PopLocalFrame(nullptr);
        return false;
    }

    jclass loaderCls = env->FindClass("java/lang/ClassLoader");
    jmethodID getSystemLoader = env->GetStaticMethodID(
            loaderCls, "getSystemClassLoader", "()Ljava/lang/ClassLoader;");
    jobject parentLoader = env->CallStaticObjectMethod(loaderCls, getSystemLoader);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        parentLoader = nullptr;
    }

    jclass dclCls = env->FindClass("dalvik/system/DexClassLoader");
    jmethodID dclCtor = env->GetMethodID(
            dclCls, "<init>",
            "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/ClassLoader;)V");
    jstring dexPath = env->NewStringUTF(apkPath);
    jobject dexLoader = env->NewObject(dclCls, dclCtor, dexPath, optDir, nullptr, parentLoader);
    if (env->ExceptionCheck() || !dexLoader) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        LOGE("Falha ao criar DexClassLoader");
        env->PopLocalFrame(nullptr);
        return false;
    }

    jmethodID loadClass = env->GetMethodID(
            loaderCls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring className = env->NewStringUTF("com.mod.injector.InGameMenu");
    jclass menuCls = (jclass)env->CallObjectMethod(dexLoader, loadClass, className);
    if (env->ExceptionCheck() || !menuCls) {
        if (env->ExceptionCheck()) {
            env->ExceptionDescribe();
            env->ExceptionClear();
        }
        LOGE("Falha ao carregar InGameMenu do APK");
        env->PopLocalFrame(nullptr);
        return false;
    }

    if (env->RegisterNatives(menuCls, g_menuMethods,
                             sizeof(g_menuMethods) / sizeof(g_menuMethods[0])) != JNI_OK) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        LOGE("Falha ao registrar metodos nativos do menu");
        env->PopLocalFrame(nullptr);
        return false;
    }

    jmethodID showMethod = env->GetStaticMethodID(
            menuCls, "show", "(Landroid/app/Activity;)V");
    if (!showMethod) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        LOGE("Metodo InGameMenu.show nao encontrado");
        env->PopLocalFrame(nullptr);
        return false;
    }
    env->CallStaticVoidMethod(menuCls, showMethod, activity);
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
        LOGE("Excecao ao chamar InGameMenu.show");
    } else {
        ok = true;
        LOGI("InGameMenu.show chamado com sucesso");
    }

    env->PopLocalFrame(nullptr);
    return ok;
}

/* ---------- thread de inicializacao ---------- */

static void* init_thread(void*) {
    LOGI("libespmod carregada; aguardando jogo...");

    uintptr_t il2cppBase = 0;
    int attempts = 0;
    // Aguarda ate ~120 segundos o jogo carregar e a Activity aparecer.
    while (attempts < 240) {
        attempts++;

        if (il2cppBase == 0) {
            il2cppBase = find_module_base("libil2cpp.so");
            if (il2cppBase) {
                LOGI("libil2cpp.so base: %p", (void*)il2cppBase);
                LOGI("Camera::get_main: %p", (void*)(il2cppBase + RVA_CAMERA_GET_MAIN));
                LOGI("Camera::WorldToScreenPoint: %p", (void*)(il2cppBase + RVA_WORLD_TO_SCREEN));
                LOGI("Player::GetBoundingBoxList: %p", (void*)(il2cppBase + RVA_GET_BOUNDING_BOX));
            }
        }

        if (!g_menu_shown) {
            JNIEnv* env = nullptr;
            bool attached = false;
            if (ensure_vm_and_env(&env, &attached)) {
                jobject activity = find_current_activity(env);
                if (activity) {
                    LOGI("Activity encontrada: %p", activity);
                    if (show_menu(env, activity)) {
                        pthread_mutex_lock(&g_lock);
                        g_menu_shown = true;
                        pthread_mutex_unlock(&g_lock);
                    }
                    env->DeleteLocalRef(activity);
                }
                if (attached) g_vm->DetachCurrentThread();
            }
        }

        if (g_menu_shown && il2cppBase != 0) {
            break;
        }
        usleep(500000);
    }

    if (g_menu_shown) {
        LOGI("Menu carregado no jogo com sucesso");
    } else {
        LOGE("Menu nao pode ser carregado (Activity nao encontrada?)");
    }
    return nullptr;
}

__attribute__((constructor)) static void entry() {
    LOGI("libespmod.so carregada no processo");
    pthread_t thread;
    if (pthread_create(&thread, nullptr, init_thread, nullptr) == 0) {
        pthread_detach(thread);
    }
}
