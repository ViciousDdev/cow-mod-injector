/**
 * Frida Hook Script for Unity IL2CPP (COW.GamePlay / COM-like Game)
 * Based on dump.cs analysis:
 * - Camera.get_main RVA: 0x1c5c8cc
 * - Camera.WorldToScreenPoint RVA: 0x1c5c2dc
 * - Player.GetBoundingBoxList RVA: 0x160619c
 */

setImmediate(function() {
    console.log("[*] Carregando script Frida para ESP & Aimbot...");

    var libil2cpp = Process.findModuleByName("libil2cpp.so");
    if (!libil2cpp) {
        console.log("[-] libil2cpp.so não encontrada! Aguarde o jogo carregar.");
        return;
    }

    console.log("[+] libil2cpp.so encontrada no endereço: " + libil2cpp.base);

    // Definição dos RVAs extraídos do dump.cs
    const RVA_CAMERA_GET_MAIN = 0x1c5c8cc;
    const RVA_WORLD_TO_SCREEN = 0x1c5c2dc;
    const RVA_GET_BOUNDING_BOX = 0x160619c;

    var ptrGetMain = libil2cpp.base.add(RVA_CAMERA_GET_MAIN);
    var ptrWorldToScreen = libil2cpp.base.add(RVA_WORLD_TO_SCREEN);
    var ptrGetBoundingBox = libil2cpp.base.add(RVA_GET_BOUNDING_BOX);

    console.log("[+] Hookando Camera.get_main em: " + ptrGetMain);
    Interceptor.attach(ptrGetMain, {
        onLeave: function(retval) {
            if (!retval.isNull()) {
                // retval contém o ponteiro para a instância da Camera.main
                // Você pode armazenar isso globalmente para usar nas projeções 3D -> 2D
            }
        }
    });

    console.log("[+] Hookando Camera.WorldToScreenPoint em: " + ptrWorldToScreen);
    Interceptor.attach(ptrWorldToScreen, {
        onEnter: function(args) {
            // args[0] = self (Camera instance)
            // args[1] = ref Vector3 position (ou ponteiro para Vector3)
            // console.log("[*] WorldToScreenPoint chamado");
        },
        onLeave: function(retval) {
            // retval = Vector3 screen position
        }
    });

    console.log("[+] Hookando Player.GetBoundingBoxList em: " + ptrGetBoundingBox);
    Interceptor.attach(ptrGetBoundingBox, {
        onEnter: function(args) {
            // args[0] = this (Player instance)
            // Aqui você pode inspecionar o player, verificar se é inimigo e pegar suas bounding boxes para ESP
        },
        onLeave: function(retval) {
            // retval = List<...> contendo as bounding boxes
        }
    });

    console.log("[+] Hooks aplicados com sucesso! Pronto para testes.");
});
