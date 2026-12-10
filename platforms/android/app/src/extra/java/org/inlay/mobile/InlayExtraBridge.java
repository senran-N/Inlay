package org.inlay.mobile;

import android.app.Activity;
import android.os.Build;

/** Optional native bridge; excluded from the default mobile source set. */
public final class InlayExtraBridge {
    private InlayExtraBridge() {}
    // Invoked only by an explicitly registered extra backend after per-call authorization.
    private static native boolean inlayExtraWasCancelled(long id);
    private static final java.util.concurrent.ConcurrentMap<Long, android.os.CancellationSignal> extraAuth = new java.util.concurrent.ConcurrentHashMap<>();
    private static final java.util.concurrent.atomic.AtomicInteger nextNotification = new java.util.concurrent.atomic.AtomicInteger();
    public static void inlayExtraCancel(long id) {
        android.os.CancellationSignal s = extraAuth.get(id);
        if (s != null) s.cancel();
    }
    public static void inlayExtraBiometric(Activity activity, byte[] unused, long id) {
        activity.runOnUiThread(() -> {
            if (inlayExtraWasCancelled(id) || activity.isFinishing() || activity.isDestroyed()) { finishRequest(id, 1); return; }
            if (Build.VERSION.SDK_INT < 28) { finishRequest(id, 6); return; }
            if (activity.checkSelfPermission(android.Manifest.permission.USE_BIOMETRIC) != android.content.pm.PackageManager.PERMISSION_GRANTED) {
                finishRequest(id, 5); return;
            }
            int prompt = activity.getResources().getIdentifier("inlay_biometric_reason", "string", activity.getPackageName());
            if (prompt == 0) { finishRequest(id, 5); return; }
            android.os.CancellationSignal signal = new android.os.CancellationSignal();
            extraAuth.put(id, signal);
            java.util.function.IntConsumer done = result -> {
                if (extraAuth.remove(id, signal)) finishRequest(id, result);
            };
            try {
                if (inlayExtraWasCancelled(id)) { done.accept(1); return; }
                android.hardware.biometrics.BiometricPrompt bp =
                    new android.hardware.biometrics.BiometricPrompt.Builder(activity).setTitle(activity.getString(prompt))
                    .setNegativeButton(activity.getString(android.R.string.cancel), activity.getMainExecutor(), (dialog, which) -> done.accept(1)).build();
                bp.authenticate(signal, activity.getMainExecutor(), new android.hardware.biometrics.BiometricPrompt.AuthenticationCallback() {
                    @Override public void onAuthenticationSucceeded(android.hardware.biometrics.BiometricPrompt.AuthenticationResult result) {
                        done.accept(7);
                    }
                    @Override public void onAuthenticationError(int code, CharSequence message) {
                        done.accept(code == android.hardware.biometrics.BiometricPrompt.BIOMETRIC_ERROR_CANCELED ||
                                    code == android.hardware.biometrics.BiometricPrompt.BIOMETRIC_ERROR_USER_CANCELED ? 1 : 5);
                    }
                });
            } catch (RuntimeException e) { done.accept(3); }
        });
    }
    public static void inlayExtraNotify(Activity activity, byte[] json, long id) {
        activity.runOnUiThread(() -> {
            int result = 3;
            try {
                if (inlayExtraWasCancelled(id) || activity.isFinishing() || activity.isDestroyed()) result = 1;
                else if (Build.VERSION.SDK_INT < 26) result = 6;
                else {
                    android.app.NotificationManager nm = activity.getSystemService(android.app.NotificationManager.class);
                    android.app.NotificationChannel channel = nm.getNotificationChannel("inlay_extra");
                    if (!nm.areNotificationsEnabled() || channel == null || channel.getImportance() == android.app.NotificationManager.IMPORTANCE_NONE ||
                        (Build.VERSION.SDK_INT >= 33 && activity.checkSelfPermission(android.Manifest.permission.POST_NOTIFICATIONS) !=
                         android.content.pm.PackageManager.PERMISSION_GRANTED)) result = 5;
                    else {
                        Object value = new org.json.JSONTokener(new String(json, java.nio.charset.StandardCharsets.UTF_8)).nextValue();
                        if (!(value instanceof String) || ((String)value).isEmpty()) result = 2;
                        else {
                            android.app.Notification note = new android.app.Notification.Builder(activity, "inlay_extra")
                                .setSmallIcon(activity.getApplicationInfo().icon).setContentText((String)value)
                                .setVisibility(android.app.Notification.VISIBILITY_PRIVATE).setAutoCancel(true).build();
                            nm.notify("inlay_extra", nextNotification.incrementAndGet(), note);
                            result = 8;
                        }
                    }
                }
            } catch (org.json.JSONException e) { result = 2; }
              catch (RuntimeException e) { result = 3; }
            finishRequest(id, result);
        });
    }
    private static native void finishRequest(long id, int result);
    public static void inlayExtraShare(Activity activity, byte[] json, long id) {
        activity.runOnUiThread(() -> {
            int result = 3;
            try {
                if (inlayExtraWasCancelled(id) || activity.isFinishing() || activity.isDestroyed()) result = 1;
                else {
                    Object v = new org.json.JSONTokener(new String(json, java.nio.charset.StandardCharsets.UTF_8)).nextValue();
                    if (!(v instanceof String) || ((String)v).isEmpty()) result = 2;
                    else {
                        android.content.Intent intent = new android.content.Intent(android.content.Intent.ACTION_SEND);
                        intent.setType("text/plain");
                        intent.putExtra(android.content.Intent.EXTRA_TEXT, (String)v);
                        activity.startActivity(android.content.Intent.createChooser(intent, null));
                        result = 0; // The system accepted a chooser request; not proof it was viewed or sent.
                    }
                }
            } catch (org.json.JSONException e) { result = 2; }
              catch (RuntimeException e) { result = 3; }
            finishRequest(id, result);
        });
    }
}
