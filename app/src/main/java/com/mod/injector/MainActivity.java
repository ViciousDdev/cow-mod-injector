package com.mod.injector;

import android.os.Bundle;
import android.widget.Button;
import android.widget.TextView;
import android.widget.Toast;
import androidx.appcompat.app.AppCompatActivity;
import java.io.DataOutputStream;

public class MainActivity extends AppCompatActivity {

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        
        TextView tv = new TextView(this);
        tv.setText("Mod Injector - COW ESP\nTarget: com.dts.privateprojectth");
        tv.setPadding(32, 32, 32, 32);

        Button btnInject = new Button(this);
        btnInject.setText("Inject .so via Root");
        btnInject.setOnClickListener(v -> injectMod());

        android.widget.LinearLayout layout = new android.widget.LinearLayout(this);
        layout.setOrientation(android.widget.LinearLayout.VERTICAL);
        layout.addView(tv);
        layout.addView(btnInject);

        setContentView(layout);
    }

    private void injectMod() {
        try {
            Process process = Runtime.getRuntime().exec("su");
            DataOutputStream os = new DataOutputStream(process.getOutputStream());
            
            // Exemplo de comando root para injetar ou interagir com o processo
            os.writeBytes("echo 'Injetando Mod...' \n");
            os.writeBytes("exit\n");
            os.flush();
            process.waitFor();

            Toast.makeText(this, "Comando de Injeção executado via Root!", Toast.LENGTH_LONG).show();
        } catch (Exception e) {
            Toast.makeText(this, "Erro ao injetar: " + e.getMessage(), Toast.LENGTH_LONG).show();
        }
    }
}
