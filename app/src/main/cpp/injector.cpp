/**
 * cow_injector - injeta uma .so em um processo Android arm64 usando ptrace.
 *
 * Uso: cow_injector <pid> <caminho_da_lib.so>
 *
 * Resolve mmap em libc.so e dlopen em libdl.so do proprio processo alvo,
 * aloca memoria remota, escreve o caminho da lib e chama dlopen remotamente.
 */

#include <sys/ptrace.h>
#include <sys/wait.h>
#include <sys/uio.h>
#include <sys/types.h>
#include <elf.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifndef NT_PRSTATUS
#define NT_PRSTATUS 1
#endif

#ifndef RTLD_NOW
#define RTLD_NOW 2
#endif
#ifndef RTLD_GLOBAL
#define RTLD_GLOBAL 0x00100
#endif

struct a64_regs {
    uint64_t regs[31];
    uint64_t sp;
    uint64_t pc;
    uint64_t pstate;
};

static bool get_regs(pid_t pid, a64_regs* r) {
    struct iovec iov;
    iov.iov_base = r;
    iov.iov_len = sizeof(*r);
    return ptrace(PTRACE_GETREGSET, pid, (void*)(uintptr_t)NT_PRSTATUS, &iov) == 0;
}

static bool set_regs(pid_t pid, const a64_regs* r) {
    struct iovec iov;
    iov.iov_base = (void*)r;
    iov.iov_len = sizeof(*r);
    return ptrace(PTRACE_SETREGSET, pid, (void*)(uintptr_t)NT_PRSTATUS, &iov) == 0;
}

static bool write_remote(pid_t pid, uint64_t addr, const void* data, size_t len) {
    const unsigned char* p = (const unsigned char*)data;
    size_t i = 0;
    while (i < len) {
        uint64_t word = 0;
        size_t chunk = len - i;
        if (chunk > sizeof(word)) chunk = sizeof(word);
        memcpy(&word, p + i, chunk);
        if (ptrace(PTRACE_POKEDATA, pid, (void*)(uintptr_t)(addr + i),
                   (void*)(uintptr_t)word) == -1) {
            return false;
        }
        i += sizeof(word);
    }
    return true;
}

static uint64_t remote_call(pid_t pid, uint64_t func,
                            uint64_t a0, uint64_t a1, uint64_t a2,
                            uint64_t a3, uint64_t a4, uint64_t a5,
                            bool* ok) {
    *ok = false;
    a64_regs saved;
    if (!get_regs(pid, &saved)) return 0;

    a64_regs regs = saved;
    regs.regs[0] = a0;
    regs.regs[1] = a1;
    regs.regs[2] = a2;
    regs.regs[3] = a3;
    regs.regs[4] = a4;
    regs.regs[5] = a5;
    regs.regs[30] = 0; // LR = 0: retorno gera SIGSEGV que capturamos
    regs.pc = func;
    regs.sp = (saved.sp - 0x1000) & ~0xFULL;

    if (!set_regs(pid, &regs)) {
        set_regs(pid, &saved);
        return 0;
    }

    if (ptrace(PTRACE_CONT, pid, nullptr, nullptr) == -1) {
        set_regs(pid, &saved);
        return 0;
    }

    int status = 0;
    if (waitpid(pid, &status, 0) < 0) {
        set_regs(pid, &saved);
        return 0;
    }

    a64_regs after;
    bool got = get_regs(pid, &after);
    int sig = WIFSTOPPED(status) ? WSTOPSIG(status) : -1;
    set_regs(pid, &saved);

    if (!got || sig != SIGSEGV) {
        fprintf(stderr, "remote_call: parada inesperada (status=0x%x sig=%d)\n", status, sig);
        return 0;
    }
    *ok = true;
    return after.regs[0];
}

static bool vaddr_to_offset(FILE* fp, const Elf64_Ehdr* eh, uint64_t vaddr, uint64_t* out) {
    if (eh->e_phoff == 0 || eh->e_phnum == 0) return false;
    for (int i = 0; i < eh->e_phnum; i++) {
        Elf64_Phdr ph;
        if (fseek(fp, (long)(eh->e_phoff + (uint64_t)i * eh->e_phentsize), SEEK_SET) != 0) return false;
        if (fread(&ph, 1, sizeof(ph), fp) != sizeof(ph)) return false;
        if (ph.p_type != PT_LOAD) continue;
        if (vaddr >= ph.p_vaddr && vaddr < ph.p_vaddr + ph.p_filesz) {
            *out = ph.p_offset + (vaddr - ph.p_vaddr);
            return true;
        }
    }
    return false;
}

static uint64_t elf_symbol_value(const char* path, const char* symbolName) {
    FILE* fp = fopen(path, "rb");
    if (!fp) return 0;

    Elf64_Ehdr eh;
    if (fread(&eh, 1, sizeof(eh), fp) != sizeof(eh) ||
        memcmp(eh.e_ident, ELFMAG, SELFMAG) != 0 || eh.e_ident[EI_CLASS] != ELFCLASS64) {
        fclose(fp);
        return 0;
    }

    // 1) Tenta secao SHT_DYNSYM (mais simples e presente na maioria das libs).
    if (eh.e_shoff != 0 && eh.e_shnum > 0 && eh.e_shentsize >= sizeof(Elf64_Shdr)) {
        Elf64_Shdr* sh = (Elf64_Shdr*)calloc(eh.e_shnum, sizeof(Elf64_Shdr));
        if (sh) {
            bool valid = true;
            for (int i = 0; i < eh.e_shnum; i++) {
                if (fseek(fp, (long)(eh.e_shoff + (uint64_t)i * eh.e_shentsize), SEEK_SET) != 0 ||
                    fread(&sh[i], 1, sizeof(Elf64_Shdr), fp) != sizeof(Elf64_Shdr)) {
                    valid = false;
                    break;
                }
            }
            if (valid) {
                for (int i = 0; i < eh.e_shnum; i++) {
                    if (sh[i].sh_type != SHT_DYNSYM || sh[i].sh_link >= eh.e_shnum) continue;
                    Elf64_Shdr& strSh = sh[sh[i].sh_link];
                    if (sh[i].sh_entsize == 0 || sh[i].sh_size == 0 || strSh.sh_size == 0) continue;
                    size_t symCount = sh[i].sh_size / sh[i].sh_entsize;
                    Elf64_Sym* syms = (Elf64_Sym*)malloc(sh[i].sh_size);
                    char* strtab = (char*)malloc(strSh.sh_size + 1);
                    if (!syms || !strtab) {
                        free(syms);
                        free(strtab);
                        continue;
                    }
                    bool readOk = true;
                    if (fseek(fp, (long)sh[i].sh_offset, SEEK_SET) != 0 ||
                        fread(syms, 1, sh[i].sh_size, fp) != sh[i].sh_size) readOk = false;
                    if (readOk && (fseek(fp, (long)strSh.sh_offset, SEEK_SET) != 0 ||
                                   fread(strtab, 1, strSh.sh_size, fp) != strSh.sh_size)) readOk = false;
                    uint64_t found = 0;
                    if (readOk) {
                        strtab[strSh.sh_size] = '\0';
                        for (size_t s = 0; s < symCount; s++) {
                            if (syms[s].st_name < strSh.sh_size && syms[s].st_value != 0 &&
                                strcmp(strtab + syms[s].st_name, symbolName) == 0) {
                                found = syms[s].st_value;
                                break;
                            }
                        }
                    }
                    free(syms);
                    free(strtab);
                    if (found) {
                        free(sh);
                        fclose(fp);
                        return found;
                    }
                }
            }
            free(sh);
        }
    }

    // 2) Fallback via PT_DYNAMIC (libs sem section headers).
    if (eh.e_phoff != 0 && eh.e_phnum > 0) {
        Elf64_Phdr dynPh;
        bool hasDyn = false;
        for (int i = 0; i < eh.e_phnum; i++) {
            Elf64_Phdr ph;
            if (fseek(fp, (long)(eh.e_phoff + (uint64_t)i * eh.e_phentsize), SEEK_SET) != 0) break;
            if (fread(&ph, 1, sizeof(ph), fp) != sizeof(ph)) break;
            if (ph.p_type == PT_DYNAMIC) {
                dynPh = ph;
                hasDyn = true;
                break;
            }
        }
        if (hasDyn && dynPh.p_filesz >= sizeof(Elf64_Dyn)) {
            size_t n = dynPh.p_filesz / sizeof(Elf64_Dyn);
            Elf64_Dyn* dyn = (Elf64_Dyn*)malloc(dynPh.p_filesz);
            if (dyn && fseek(fp, (long)dynPh.p_offset, SEEK_SET) == 0 &&
                fread(dyn, 1, dynPh.p_filesz, fp) == dynPh.p_filesz) {
                uint64_t symtab = 0, strtab = 0, hash = 0, gnuHash = 0, syment = sizeof(Elf64_Sym);
                for (size_t i = 0; i < n && dyn[i].d_tag != DT_NULL; i++) {
                    switch (dyn[i].d_tag) {
                        case DT_SYMTAB: symtab = dyn[i].d_un.d_ptr; break;
                        case DT_STRTAB: strtab = dyn[i].d_un.d_ptr; break;
                        case DT_HASH: hash = dyn[i].d_un.d_ptr; break;
                        case DT_GNU_HASH: gnuHash = dyn[i].d_un.d_ptr; break;
                        case DT_SYMENT: syment = dyn[i].d_un.d_val; break;
                        default: break;
                    }
                }
                uint64_t symOff = 0, strOff = 0;
                if (symtab && strtab && vaddr_to_offset(fp, &eh, symtab, &symOff) &&
                    vaddr_to_offset(fp, &eh, strtab, &strOff)) {
                    size_t count = 0;
                    if (hash) {
                        uint64_t hashOff = 0;
                        if (vaddr_to_offset(fp, &eh, hash, &hashOff)) {
                            uint32_t hashHdr[2] = {0, 0};
                            if (fseek(fp, (long)hashOff, SEEK_SET) == 0 &&
                                fread(hashHdr, sizeof(uint32_t), 2, fp) == 2) {
                                count = hashHdr[1]; // nchain
                            }
                        }
                    }
                    uint64_t found = 0;
                    if (count == 0 && gnuHash) {
                        // Sem DT_HASH: assume limite generoso e valida pela strtab.
                        count = 4096;
                    }
                    if (count > 0 && count < 200000) {
                        Elf64_Sym sym;
                        char nameBuf[512];
                        for (size_t s = 0; s < count; s++) {
                            if (fseek(fp, (long)(symOff + s * syment), SEEK_SET) != 0) break;
                            if (fread(&sym, 1, sizeof(sym), fp) != sizeof(sym)) break;
                            if (sym.st_name == 0 || sym.st_value == 0) continue;
                            if (fseek(fp, (long)(strOff + sym.st_name), SEEK_SET) != 0) continue;
                            size_t got = fread(nameBuf, 1, sizeof(nameBuf) - 1, fp);
                            nameBuf[got] = '\0';
                            if (strcmp(nameBuf, symbolName) == 0) {
                                found = sym.st_value;
                                break;
                            }
                        }
                    }
                    free(dyn);
                    fclose(fp);
                    return found;
                }
            }
            free(dyn);
        }
    }

    fclose(fp);
    return 0;
}

static bool find_module(pid_t pid, const char* moduleName, char* pathOut, size_t pathOutSize,
                        uint64_t* baseOut) {
    char mapsPath[64];
    snprintf(mapsPath, sizeof(mapsPath), "/proc/%d/maps", (int)pid);
    FILE* fp = fopen(mapsPath, "r");
    if (!fp) return false;

    char line[1024];
    uint64_t bestBase = 0;
    char bestPath[512] = {0};
    while (fgets(line, sizeof(line), fp)) {
        unsigned long start = 0, end = 0, offset = 0;
        char perms[8] = {0};
        char path[512] = {0};
        int n = sscanf(line, "%lx-%lx %7s %lx %*s %*s %511[^\n]",
                       &start, &end, perms, &offset, path);
        if (n < 5) continue;
        char* slash = strrchr(path, '/');
        const char* baseName = slash ? slash + 1 : path;
        if (strcmp(baseName, moduleName) != 0) continue;
        uint64_t base = (uint64_t)start - (uint64_t)offset;
        if (bestBase == 0 || base < bestBase) {
            bestBase = base;
            strncpy(bestPath, path, sizeof(bestPath) - 1);
            bestPath[sizeof(bestPath) - 1] = '\0';
        }
    }
    fclose(fp);

    if (bestBase == 0 || !bestPath[0]) return false;
    strncpy(pathOut, bestPath, pathOutSize - 1);
    pathOut[pathOutSize - 1] = '\0';
    *baseOut = bestBase;
    return true;
}

static uint64_t resolve_remote_symbol(pid_t pid, const char* moduleName, const char* symbolName,
                                      char* pathOut, size_t pathOutSize, uint64_t* baseOut) {
    if (!find_module(pid, moduleName, pathOut, pathOutSize, baseOut)) {
        fprintf(stderr, "modulo %s nao encontrado em /proc/%d/maps\n", moduleName, (int)pid);
        return 0;
    }
    uint64_t value = elf_symbol_value(pathOut, symbolName);
    if (!value) {
        fprintf(stderr, "simbolo %s nao encontrado em %s\n", symbolName, pathOut);
        return 0;
    }
    return *baseOut + value;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "uso: %s <pid> <lib.so>\n", argv[0]);
        return 2;
    }

    pid_t pid = (pid_t)atoi(argv[1]);
    const char* libPath = argv[2];
    if (pid <= 0) {
        fprintf(stderr, "pid invalido\n");
        return 2;
    }

    char procPath[64];
    snprintf(procPath, sizeof(procPath), "/proc/%d", (int)pid);
    if (access(procPath, F_OK) != 0) {
        fprintf(stderr, "processo %d nao existe\n", (int)pid);
        return 3;
    }

    printf("injector: anexando ao pid %d\n", (int)pid);
    if (ptrace(PTRACE_ATTACH, pid, nullptr, nullptr) == -1) {
        fprintf(stderr, "PTRACE_ATTACH falhou: %s (rode como root)\n", strerror(errno));
        return 4;
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0 || !WIFSTOPPED(status)) {
        fprintf(stderr, "processo nao parou apos attach\n");
        ptrace(PTRACE_DETACH, pid, nullptr, nullptr);
        return 5;
    }

    a64_regs saved;
    if (!get_regs(pid, &saved)) {
        fprintf(stderr, "PTRACE_GETREGSET falhou: %s\n", strerror(errno));
        ptrace(PTRACE_DETACH, pid, nullptr, nullptr);
        return 6;
    }

    int result = 0;
    bool called = false;
    uint64_t remoteMem = 0;
    size_t pathLen = 0;
    uint64_t handle = 0;
    char libcPath[512] = {0}, libdlPath[512] = {0};
    uint64_t libcBase = 0, libdlBase = 0;
    uint64_t mmapAddr = resolve_remote_symbol(pid, "libc.so", "mmap",
                                              libcPath, sizeof(libcPath), &libcBase);
    uint64_t dlopenAddr = resolve_remote_symbol(pid, "libdl.so", "dlopen",
                                                libdlPath, sizeof(libdlPath), &libdlBase);
    if (!mmapAddr || !dlopenAddr) {
        result = 7;
        goto cleanup;
    }
    printf("injector: mmap=%p dlopen=%p\n", (void*)mmapAddr, (void*)dlopenAddr);

    // mmap(NULL, 4096, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0)
    remoteMem = remote_call(pid, mmapAddr,
                                     0, 0x1000, 0x3, 0x22,
                                     (uint64_t)-1, 0, &called);
    if (!called || (int64_t)remoteMem < 0 || remoteMem == 0) {
        fprintf(stderr, "mmap remoto falhou (called=%d ret=%p)\n", called ? 1 : 0, (void*)remoteMem);
        result = 8;
        goto cleanup;
    }
    printf("injector: memoria remota em %p\n", (void*)remoteMem);

    pathLen = strlen(libPath) + 1;
    if (!write_remote(pid, remoteMem, libPath, pathLen)) {
        fprintf(stderr, "escrita remota do caminho falhou: %s\n", strerror(errno));
        result = 9;
        goto cleanup;
    }

    // dlopen(path, RTLD_NOW | RTLD_GLOBAL)
    called = false;
    handle = remote_call(pid, dlopenAddr,
                                  remoteMem, RTLD_NOW | RTLD_GLOBAL,
                                  0, 0, 0, 0, &called);
    if (!called) {
        fprintf(stderr, "chamada remota de dlopen nao completou\n");
        result = 10;
        goto cleanup;
    }
    if (handle == 0) {
        fprintf(stderr, "dlopen retornou NULL para %s\n", libPath);
        result = 11;
        goto cleanup;
    }
    printf("injector: dlopen OK handle=%p\n", (void*)handle);

cleanup:
    set_regs(pid, &saved);
    ptrace(PTRACE_DETACH, pid, nullptr, nullptr);
    printf("injector: finalizado com codigo %d\n", result);
    return result;
}
