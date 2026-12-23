package com.mod.injector;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.CompoundButton;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.Switch;
import android.widget.TextView;

/**
 * Menu flutuante carregado dentro do processo do jogo.
 * Usa apenas APIs do Android framework para poder ser carregado via DexClassLoader
 * a partir do APK do injetor.
 */
public class InGameMenu {
    private static final int OPT_ESP = 0;
    private static final int OPT_BOX = 1;
    private static final int OPT_LINES = 2;
    private static final int OPT_AIMBOT = 3;
    private static final int OPT_HEAD = 4;

    private static native void nativeSetOption(int id, boolean value);
    private static native boolean nativeGetOption(int id);
    private static native void nativeLog(String msg);

    private static View sPanel;
    private static LinearLayout sContent;

    public static void show(final Activity activity) {
        if (activity == null) {
            return;
        }
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                build(activity);
            }
        });
    }

    private static int dp(Activity activity, int value) {
        return (int) (value * activity.getResources().getDisplayMetrics().density + 0.5f);
    }

    private static void build(final Activity activity) {
        if (sPanel != null) {
            if (sPanel.getParent() != null) {
                sPanel.bringToFront();
            }
            return;
        }

        final int pad = dp(activity, 12);

        LinearLayout panel = new LinearLayout(activity);
        panel.setOrientation(LinearLayout.VERTICAL);
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(0xDD121212);
        bg.setCornerRadius(dp(activity, 10));
        bg.setStroke(dp(activity, 1), 0xFF00E676);
        panel.setBackground(bg);
        panel.setPadding(pad, pad, pad, pad);
        panel.setElevation(dp(activity, 12));

        TextView title = new TextView(activity);
        title.setText("COW MOD MENU  [−]");
        title.setTextColor(0xFF00E676);
        title.setTextSize(16f);
        title.setGravity(Gravity.CENTER_VERTICAL);
        title.setPadding(0, 0, 0, dp(activity, 8));
        panel.addView(title, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout content = new LinearLayout(activity);
        content.setOrientation(LinearLayout.VERTICAL);
        panel.addView(content, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        sContent = content;

        TextView target = new TextView(activity);
        target.setText("Alvo: com.dts.privateprojectth");
        target.setTextColor(0xFFBDBDBD);
        target.setTextSize(11f);
        target.setPadding(0, 0, 0, dp(activity, 6));
        content.addView(target);

        content.addView(makeSwitch(activity, "ESP (Inimigos)", OPT_ESP));
        content.addView(makeSwitch(activity, "Caixas 2D", OPT_BOX));
        content.addView(makeSwitch(activity, "Linhas (Snaplines)", OPT_LINES));
        content.addView(makeSwitch(activity, "Aimbot", OPT_AIMBOT));
        content.addView(makeSwitch(activity, "Mira na Cabeca", OPT_HEAD));

        Button hide = new Button(activity);
        hide.setText("Minimizar");
        hide.setTextSize(12f);
        hide.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                toggleMinimized(activity);
            }
        });
        LinearLayout.LayoutParams hideLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        hideLp.topMargin = dp(activity, 6);
        content.addView(hide, hideLp);

        title.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                toggleMinimized(activity);
            }
        });

        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                dp(activity, 250), ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.START);
        lp.setMargins(dp(activity, 12), dp(activity, 70), 0, 0);

        try {
            ViewGroup decor = (ViewGroup) activity.getWindow().getDecorView();
            decor.addView(panel, lp);
            sPanel = panel;
            nativeLog("InGameMenu: painel adicionado ao DecorView");
        } catch (Throwable t) {
            nativeLog("InGameMenu: erro ao adicionar painel: " + t);
        }
    }

    private static void toggleMinimized(Activity activity) {
        if (sContent == null) {
            return;
        }
        boolean show = sContent.getVisibility() != View.VISIBLE;
        sContent.setVisibility(show ? View.VISIBLE : View.GONE);
    }

    private static Switch makeSwitch(Activity activity, String label, final int optionId) {
        Switch sw = new Switch(activity);
        sw.setText(label);
        sw.setTextColor(Color.WHITE);
        sw.setTextSize(14f);
        sw.setPadding(0, dp(activity, 2), 0, dp(activity, 2));
        boolean checked = false;
        try {
            checked = nativeGetOption(optionId);
        } catch (Throwable ignored) {
        }
        sw.setChecked(checked);
        sw.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override
            public void onCheckedChanged(CompoundButton buttonView, boolean isChecked) {
                try {
                    nativeSetOption(optionId, isChecked);
                } catch (Throwable ignored) {
                }
            }
        });
        return sw;
    }
}
