package org.inlay.mobile;

import android.content.res.Configuration;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.Window;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import org.etch.EtchBridge;
import org.libsdl.app.SDLActivity;

/**
 * SDL3 Activity hosting Etch + Inlay with edge-to-edge safe areas,
 * native IME insets, TalkBack AccessibilityNodeProvider, and low-memory trimming.
 */
public class InlayMobileActivity extends SDLActivity {
    private static boolean memoryCallbacksRegistered = false;
    private volatile Thread retiringSdlThread;
    private float fontScale;

    @Override
    public void loadLibraries() {
        super.loadLibraries();
        // Android can recreate the Activity before the first SDL surface or native app callback.
        SDLActivity.nativeSetenv("SDL_ANDROID_ALLOW_RECREATE_ACTIVITY", "1");
    }

    @Override
    protected void onDestroy() {
        if (isChangingConfigurations()) {
            retiringSdlThread = mSDLThread;
        }
        super.onDestroy();
    }

    @Override
    public void finish() {
        // SDLMain finishes on its own thread after quit. During a configuration handoff
        // that late finish would close Android's replacement Activity as well.
        if (Thread.currentThread() != retiringSdlThread) {
            super.finish();
        }
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {
            "SDL3",
            "inlay_mobile_app"
        };
    }

    @Override
    protected String getMainSharedObject() {
        return "libinlay_mobile_app.so";
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        fontScale = getResources().getConfiguration().fontScale;
        configureEdgeToEdge();
        EtchBridge.attachKeyboardInsets(this);
        if (!memoryCallbacksRegistered) {
            memoryCallbacksRegistered = true;
            EtchBridge.registerMemoryCallbacks(getApplication());
        }
        final View root = mLayout != null ? mLayout : getWindow().getDecorView();
        if (root != null) {
            EtchBridge.installAccessibilityDelegate(root);
        }
    }

    @Override
    public void onConfigurationChanged(Configuration config) {
        super.onConfigurationChanged(config);
        if (!mBrokenLibraries && config.fontScale != fontScale) {
            fontScale = config.fontScale;
            // SDL has no font-scale event. Its locale event makes Etch re-read
            // Android text preferences and invalidate cached layout on the SDL thread.
            SDLActivity.onNativeLocaleChanged();
        }
    }

    @SuppressWarnings("deprecation")
    private void configureEdgeToEdge() {
        final Window window = getWindow();
        if (window == null) return;
        if (Build.VERSION.SDK_INT >= 28) {
            final WindowManager.LayoutParams lp = window.getAttributes();
            lp.layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            window.setAttributes(lp);
        }
        if (Build.VERSION.SDK_INT >= 30) {
            window.setDecorFitsSystemWindows(false);
        } else {
            final View decor = window.getDecorView();
            decor.setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_LAYOUT_STABLE |
                View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
                View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
            );
        }
        window.setStatusBarColor(Color.TRANSPARENT);
        window.setNavigationBarColor(Color.TRANSPARENT);
        final int nightMode = getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK;
        applySystemBarAppearance(nightMode == Configuration.UI_MODE_NIGHT_YES);
    }

    /** Called from native mobile_host.cpp when the user toggles Light/Dark theme. */
    public void setSystemBarsDarkTheme(final boolean darkTheme) {
        runOnUiThread(() -> applySystemBarAppearance(darkTheme));
    }

    @SuppressWarnings("deprecation")
    private void applySystemBarAppearance(boolean darkTheme) {
        final Window window = getWindow();
        if (window == null) return;
        final boolean lightBars = !darkTheme;
        if (Build.VERSION.SDK_INT >= 30) {
            final WindowInsetsController controller = window.getInsetsController();
            if (controller != null) {
                final int mask = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                    | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
                controller.setSystemBarsAppearance(lightBars ? mask : 0, mask);
            }
        } else {
            final View decor = window.getDecorView();
            int flags = decor.getSystemUiVisibility();
            if (lightBars) {
                flags |= View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
                if (Build.VERSION.SDK_INT >= 26) flags |= View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
            } else {
                flags &= ~View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
                if (Build.VERSION.SDK_INT >= 26) flags &= ~View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
            }
            decor.setSystemUiVisibility(flags);
        }
    }
}
