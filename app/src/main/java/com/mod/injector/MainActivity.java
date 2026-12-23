package com.mod.injector;

import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import androidx.appcompat.app.AppCompatActivity;

import java.io.BufferedReader;
import java.io.DataOutputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;

public class MainActivity extends AppCompatActivity {

    private static final String TARGET_PKG = "com.dts.privateprojectth";

    private Button btnInject;
    private TextView tvStatus;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private boolean running = false;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (16 * getResources().getDisplayMetrics().density);
        layout.setPadding(pad, pad, pad, pad);

        TextView title = new TextView(this);
        title.setText("COW Mod Injector");
        title.setTextSize(22f);
        layout.addView(title);

        TextView subtitle = new TextView(this);
        subtitle.setText("Alvo: " + TARGET_PKG + "\nRequer root (su). O menu aparece dentro do jogo.");
        subtitle.setPadding(0, pad / 2, 0, pad);
        layout.addView(subtitle);

        btnInject = new Button(this);
        btnInject.setText("Injetar e Abrir o Jogo");
        btnInject.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (!running) {
                    startInjection();
                }
            }
        });
        layout.addView(btnInject);

        ScrollView scroll = new ScrollView(this);
        tvStatus = new TextView(this);
        tvStatus.setText("Pronto. Clique no botao para iniciar.");
        tvStatus.setTextSize(12f);
        tvStatus.setPadding(0, pad, 0, pad);
        scroll.addView(tvStatus);
        layout.addView(scroll);

        setContentView(layout);
    }

    private static String shQuote(String s) {
        return "'" + s.replace("'", "'\\''") + "'";
    }

    private void appendStatus(final String text) {
        ui.post(new Runnable() {
            @Override
            public void run() {
                tvStatus.append("\n" + text);
            }
        });
    }

    private void startInjection() {
        running = true;
        btnInject.setEnabled(false);
        tvStatus.setText("Iniciando injecao...\n");

        final String nativeDir = getApplicationInfo().nativeLibraryDir;
        final String apkPath = getApplicationInfo().sourceDir;

        final String script =
                "PKG=" + shQuote(TARGET_PKG) + "\n" +
                "SRC_LIB=" + shQuote(nativeDir + "/libespmod.so") + "\n" +
                "SRC_INJ=" + shQuote(nativeDir + "/libinjector.so") + "\n" +
                "APK=" + shQuote(apkPath) + "\n" +
                "INJ=/data/local/tmp/cow_injector\n" +
                "TMP_LIB=/data/local/tmp/libespmod.so\n" +
                "echo '== verificando root =='\n" +
                "id\n" +
                "if [ ! -f \"$SRC_LIB\" ]; then echo \"ERRO: libespmod.so ausente em $SRC_LIB\"; exit 11; fi\n" +
                "if [ ! -f \"$SRC_INJ\" ]; then echo \"ERRO: libinjector.so ausente em $SRC_INJ\"; exit 12; fi\n" +
                "cp -f \"$SRC_LIB\" \"$TMP_LIB\" || exit 13\n" +
                "chmod 755 \"$TMP_LIB\"\n" +
                "cp -f \"$SRC_INJ\" \"$INJ\" || exit 14\n" +
                "chmod 755 \"$INJ\"\n" +
                "echo \"$APK\" > /data/local/tmp/cow_mod_apk_path\n" +
                "chmod 644 /data/local/tmp/cow_mod_apk_path\n" +
                "GAME_DIR=/data/user/0/$PKG\n" +
                "[ -d \"$GAME_DIR\" ] || GAME_DIR=/data/data/$PKG\n" +
                "TARGET_LIB=\"$TMP_LIB\"\n" +
                "if [ -d \"$GAME_DIR\" ]; then\n" +
                "  UID_GAME=$(stat -c %u \"$GAME_DIR\" 2>/dev/null)\n" +
                "  if cp -f \"$SRC_LIB\" \"$GAME_DIR/libespmod.so\" 2>/dev/null; then\n" +
                "    chmod 755 \"$GAME_DIR/libespmod.so\"\n" +
                "    [ -n \"$UID_GAME\" ] && chown \"$UID_GAME:$UID_GAME\" \"$GAME_DIR/libespmod.so\" 2>/dev/null\n" +
                "    chcon u:object_r:app_data_file:s0 \"$GAME_DIR/libespmod.so\" 2>/dev/null\n" +
                "    TARGET_LIB=\"$GAME_DIR/libespmod.so\"\n" +
                "  fi\n" +
                "fi\n" +
                "echo \"lib alvo: $TARGET_LIB\"\n" +
                "setprop wrap.$PKG '' 2>/dev/null || true\n" +
                "magisk resetprop wrap.$PKG '' 2>/dev/null || true\n" +
                "am force-stop \"$PKG\" >/dev/null 2>&1\n" +
                "monkey -p \"$PKG\" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1\n" +
                "echo 'jogo iniciado, aguardando processo...'\n" +
                "PID=''\n" +
                "i=0\n" +
                "while [ $i -lt 30 ]; do\n" +
                "  PID=$(pidof \"$PKG\" 2>/dev/null | tr ' ' '\\n' | head -n 1)\n" +
                "  [ -n \"$PID\" ] && break\n" +
                "  sleep 1\n" +
                "  i=$((i+1))\n" +
                "done\n" +
                "if [ -z \"$PID\" ]; then echo 'ERRO: processo do jogo nao apareceu'; exit 21; fi\n" +
                "echo \"pid do jogo: $PID\"\n" +
                "GAME_LIBDIR=$(grep -m1 'libil2cpp.so' \"/proc/$PID/maps\" 2>/dev/null | sed 's/.* //' | sed 's#/[^/]*$##')\n" +
                "if [ -n \"$GAME_LIBDIR\" ] && [ -d \"$GAME_LIBDIR\" ]; then\n" +
                "  if cp -f \"$SRC_LIB\" \"$GAME_LIBDIR/libespmod.so\" 2>/dev/null; then\n" +
                "    chmod 755 \"$GAME_LIBDIR/libespmod.so\" 2>/dev/null\n" +
                "    chown \"$UID_GAME:$UID_GAME\" \"$GAME_LIBDIR/libespmod.so\" 2>/dev/null\n" +
                "    echo \"lib copiada para libdir do jogo: $GAME_LIBDIR\"\n" +
                "  else\n" +
                "    echo 'nao foi possivel escrever na libdir do jogo; usando fallback'\n" +
                "  fi\n" +
                "fi\n" +
                "OK=0\n" +
                "for P in $(pidof \"$PKG\" 2>/dev/null); do\n" +
                "  if [ -f \"$GAME_LIBDIR/libespmod.so\" ]; then TARGET_LIB=\"$GAME_LIBDIR/libespmod.so\"; fi\n" +
                "  echo \"tentando injetar no pid $P com $TARGET_LIB ...\"\n" +
                "  \"$INJ\" \"$P\" \"$TARGET_LIB\"\n" +
                "  RC=$?\n" +
                "  echo \"injector pid $P retornou $RC\"\n" +
                "  [ $RC -eq 0 ] && OK=1\n" +
                "done\n" +
                "if [ $OK -eq 0 ]; then\n" +
                "  echo 'ptrace falhou; tentando fallback wrap/LD_PRELOAD...'\n" +
                "  WRAP=/data/local/tmp/cow_wrap.sh\n" +
                "  printf '#!/system/bin/sh\\nexport LD_PRELOAD=%s\\nexec \"$@\"\\n' \"$TARGET_LIB\" > \"$WRAP\"\n" +
                "  chmod 755 \"$WRAP\"\n" +
                "  setprop wrap.\"$PKG\" \"$WRAP\" 2>/dev/null || magisk resetprop wrap.\"$PKG\" \"$WRAP\" 2>/dev/null || true\n" +
                "  echo \"wrap.$PKG=$(getprop wrap.$PKG)\"\n" +
                "  am force-stop \"$PKG\" >/dev/null 2>&1\n" +
                "  monkey -p \"$PKG\" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1\n" +
                "  echo 'fallback wrap iniciado'\n" +
                "fi\n" +
                "echo '== concluido =='\n" +
                "exit 0\n";

        Thread worker = new Thread(new Runnable() {
            @Override
            public void run() {
                final StringBuilder all = new StringBuilder();
                int exitCode = -1;
                try {
                    ProcessBuilder pb = new ProcessBuilder("su");
                    pb.redirectErrorStream(true);
                    Process process = pb.start();
                    DataOutputStream os = new DataOutputStream(process.getOutputStream());
                    os.write(script.getBytes(StandardCharsets.UTF_8));
                    os.flush();
                    os.close();

                    BufferedReader reader = new BufferedReader(
                            new InputStreamReader(process.getInputStream(), StandardCharsets.UTF_8));
                    String line;
                    while ((line = reader.readLine()) != null) {
                        all.append(line).append('\n');
                        appendStatus(line);
                    }
                    reader.close();
                    exitCode = process.waitFor();
                } catch (Exception e) {
                    all.append("EXCECAO: ").append(e.toString()).append('\n');
                    appendStatus("EXCECAO: " + e);
                }

                final int code = exitCode;
                final String output = all.toString();
                ui.post(new Runnable() {
                    @Override
                    public void run() {
                        running = false;
                        btnInject.setEnabled(true);
                        boolean ok = output.contains("== concluido ==");
                        if (ok) {
                            Toast.makeText(MainActivity.this,
                                    "Injecao executada. O menu deve aparecer no jogo.",
                                    Toast.LENGTH_LONG).show();
                        } else {
                            Toast.makeText(MainActivity.this,
                                    "Falha na injecao (codigo " + code + "). Veja o log.",
                                    Toast.LENGTH_LONG).show();
                        }
                    }
                });
            }
        }, "injector-worker");
        worker.start();
    }
}
