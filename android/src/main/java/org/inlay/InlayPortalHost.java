package org.inlay;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Outline;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.Message;
import android.view.View;
import android.view.ViewOutlineProvider;
import android.widget.FrameLayout;
import android.webkit.JavascriptInterface;
import android.webkit.PermissionRequest;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebView;
import android.webkit.WebViewClient;

import androidx.webkit.WebViewCompat;
import androidx.webkit.WebViewFeature;

import org.json.JSONObject;

import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;

public final class InlayPortalHost {
    private static final int MAX_PENDING_EVENTS = 128;
    private static final int MAX_PENDING_POPUPS = 4;
    private static final long POPUP_PROXY_TIMEOUT_MS = 5000L;
    private static final int MAX_TEXT = 256 * 1024;
    private static final int MESSAGE = 1, TITLE = 2, LOADING = 3, SOURCE = 4;
    private static final int NAV_ALLOW = 0, NAV_BLOCK = 1, NAV_OPEN_EXTERNAL = 2;
    private static final String BRIDGE_INIT_SCRIPT =
            "window.__inlayPostMessage=function(m){"
            + "var s=typeof m==='string'?m:JSON.stringify(m);"
            + "window.inlay.postMessage(s);};";
    private static String processProfile;

    private final Activity activity;
    private final Handler uiHandler = new Handler(Looper.getMainLooper());
    private final ArrayDeque<Event> events = new ArrayDeque<>();
    private final HashSet<WebView> pendingPopups = new HashSet<>();
    private final Object handleLock = new Object();
    private FrameLayout clip;
    private WebView web;
    private boolean documentStart;
    private volatile boolean back, forward, closed;
    private long nativeHandle;
    private float radiusPx;
    private float zoomFactor = 1.0f;

    private static final class Event {
        final int type;
        final byte[] text;
        final boolean flag;

        Event(int type, byte[] text, boolean flag) {
            this.type = type;
            this.text = text;
            this.flag = flag;
        }
    }

    private InlayPortalHost(Activity activity) {
        this.activity = activity;
    }

    private float displayDensity() {
        float d = activity.getResources().getDisplayMetrics().density;
        return d > 0.0f ? d : 1.0f;
    }

    public static InlayPortalHost createPortal(Activity activity, byte[] profileBytes, boolean transparent,
                                                boolean domStorage, int width, int height) {
        String profile = decode(profileBytes);
        InlayPortalHost host = new InlayPortalHost(activity);
        FutureTask<InlayPortalHost> init = new FutureTask<>(() ->
                host.attach(profile, transparent, domStorage, width, height) ? host : null);
        activity.runOnUiThread(init);
        try {
            return init.get();
        } catch (InterruptedException interrupted) {
            host.destroyPortal();
            Thread.currentThread().interrupt();
            return null;
        } catch (ExecutionException failed) {
            host.destroyPortal();
            return null;
        }
    }

    public void setNativeHandle(long handle) {
        synchronized (handleLock) {
            if (!closed) {
                nativeHandle = handle;
            }
        }
    }

    private static boolean isAllowedExternalUrl(String url) {
        if (url == null || url.isEmpty() || url.length() > MAX_TEXT) return false;
        for (int i = 0; i < url.length(); ++i) {
            char ch = url.charAt(i);
            if (ch < 0x20 || ch == 0x7F) return false;
        }
        Uri uri = Uri.parse(url);
        if (uri == null) return false;
        String scheme = uri.getScheme();
        if (scheme == null) return false;
        if ("http".equalsIgnoreCase(scheme) || "https".equalsIgnoreCase(scheme)) {
            String host = uri.getHost();
            return host != null && !host.isEmpty();
        }
        if ("mailto".equalsIgnoreCase(scheme)) {
            String ssp = uri.getSchemeSpecificPart();
            return ssp != null && !ssp.trim().isEmpty();
        }
        return false;
    }

    private boolean evaluateNavigation(String url, boolean isNewWindow) {
        if (url == null) return true;
        byte[] bytes = url.getBytes(StandardCharsets.UTF_8);
        if (bytes.length > MAX_TEXT) return true;
        int decision;
        synchronized (handleLock) {
            if (closed || nativeHandle == 0L) return true;
            decision = nativeOnNavCheck(nativeHandle, bytes, isNewWindow);
        }
        if (decision == NAV_ALLOW) return false;
        if (decision == NAV_OPEN_EXTERNAL && isAllowedExternalUrl(url)) {
            try {
                Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
                activity.startActivity(intent);
            } catch (Throwable ignored) {
            }
        }
        return true;
    }

    private boolean attach(String profile, boolean transparent, boolean domStorage, int width, int height) {
        if (closed) return false;
        FrameLayout root = activity.findViewById(android.R.id.content);
        if (root == null) return false;
        if (processProfile == null) {
            if (!profile.isEmpty()) {
                if (Build.VERSION.SDK_INT < 28) return false;
                WebView.setDataDirectorySuffix(profile);
            }
            processProfile = profile;
        } else if (!profile.isEmpty() && !processProfile.equals(profile)) {
            return false;
        }
        float density = displayDensity();
        int widthPx = Math.max(0, Math.round(width * density));
        int heightPx = Math.max(0, Math.round(height * density));
        clip = new FrameLayout(activity);
        clip.setVisibility(View.GONE);
        web = new WebView(activity);
        web.getSettings().setJavaScriptEnabled(true);
        web.getSettings().setDomStorageEnabled(domStorage);
        web.getSettings().setAllowFileAccess(false);
        web.getSettings().setAllowContentAccess(false);
        web.getSettings().setSupportMultipleWindows(true);
        if (transparent) web.setBackgroundColor(Color.TRANSPARENT);
        web.addJavascriptInterface(new MessageBridge(), "inlay");
        documentStart = WebViewFeature.isFeatureSupported(WebViewFeature.DOCUMENT_START_SCRIPT);
        if (documentStart) {
            WebViewCompat.addDocumentStartJavaScript(web, BRIDGE_INIT_SCRIPT, Collections.singleton("*"));
        }
        web.setWebViewClient(new WebViewClient() {
            @Override
            public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                if (request == null || !request.isForMainFrame()) return false;
                Uri uri = request.getUrl();
                return evaluateNavigation(uri != null ? uri.toString() : null, false);
            }

            @SuppressWarnings("deprecation")
            @Override
            public boolean shouldOverrideUrlLoading(WebView view, String url) {
                return evaluateNavigation(url, false);
            }

            @Override
            public void onPageStarted(WebView view, String url, android.graphics.Bitmap icon) {
                if (!documentStart) {
                    view.evaluateJavascript(BRIDGE_INIT_SCRIPT, null);
                }
                enqueue(LOADING, null, true);
            }

            @Override
            public void doUpdateVisitedHistory(WebView view, String url, boolean reload) {
                back = view.canGoBack();
                forward = view.canGoForward();
                enqueue(SOURCE, url, false);
            }

            @Override
            public void onPageFinished(WebView view, String url) {
                enqueue(LOADING, null, false);
            }

            @Override
            public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
                if (request != null && request.isForMainFrame()) enqueue(LOADING, null, false);
            }
        });
        web.setWebChromeClient(new WebChromeClient() {
            @Override
            public void onReceivedTitle(WebView view, String title) {
                enqueue(TITLE, title, false);
            }

            @Override
            public void onPermissionRequest(PermissionRequest request) {
                if (request == null) return;
                Uri originUri = request.getOrigin();
                String origin = originUri != null ? originUri.toString() : "";
                String[] res = request.getResources();
                String kind = "unknown";
                if (res != null) {
                    boolean cam = false, mic = false;
                    for (String r : res) {
                        if (PermissionRequest.RESOURCE_VIDEO_CAPTURE.equals(r)) cam = true;
                        else if (PermissionRequest.RESOURCE_AUDIO_CAPTURE.equals(r)) mic = true;
                    }
                    if (cam && mic) kind = "camera+microphone";
                    else if (cam) kind = "camera";
                    else if (mic) kind = "microphone";
                    else if (res.length > 0 && res[0] != null) kind = res[0];
                }
                byte[] origBytes = origin.getBytes(StandardCharsets.UTF_8);
                byte[] kindBytes = kind.getBytes(StandardCharsets.UTF_8);
                boolean allow = false;
                synchronized (handleLock) {
                    if (!closed && nativeHandle != 0L && origBytes.length <= MAX_TEXT && kindBytes.length <= 256) {
                        allow = nativeOnPermCheck(nativeHandle, origBytes, kindBytes);
                    }
                }
                if (allow) request.grant(res != null ? res : new String[0]);
                else request.deny();
            }

            @Override
            public boolean onCreateWindow(WebView view, boolean isDialog, boolean isUserGesture, Message resultMsg) {
                if (closed || resultMsg == null || !(resultMsg.obj instanceof WebView.WebViewTransport)) return false;
                WebView.HitTestResult hit = view.getHitTestResult();
                String extra = hit != null ? hit.getExtra() : null;
                if (extra != null && !extra.isEmpty()) {
                    if (!evaluateNavigation(extra, true)) {
                        view.loadUrl(extra);
                    }
                    return false;
                }
                if (pendingPopups.size() >= MAX_PENDING_POPUPS) return false;
                final WebView popupProxy = new WebView(activity);
                popupProxy.getSettings().setJavaScriptEnabled(false);
                popupProxy.getSettings().setAllowFileAccess(false);
                popupProxy.getSettings().setAllowContentAccess(false);
                pendingPopups.add(popupProxy);
                final Runnable[] timeoutTask = new Runnable[1];
                timeoutTask[0] = () -> disposePopupProxy(popupProxy, null);
                uiHandler.postDelayed(timeoutTask[0], POPUP_PROXY_TIMEOUT_MS);
                popupProxy.setWebChromeClient(new WebChromeClient() {
                    @Override
                    public void onCloseWindow(WebView window) {
                        disposePopupProxy(popupProxy, timeoutTask[0]);
                    }
                });
                popupProxy.setWebViewClient(new WebViewClient() {
                    private boolean handled = false;
                    private boolean handleUrl(String target) {
                        if (handled) return true;
                        handled = true;
                        if (target != null && !target.isEmpty() &&
                                !evaluateNavigation(target, true) && !closed && web != null) {
                            web.loadUrl(target);
                        }
                        disposePopupProxy(popupProxy, timeoutTask[0]);
                        return true;
                    }
                    @Override
                    public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest req) {
                        if (req == null || !req.isForMainFrame()) return false;
                        Uri u = req.getUrl();
                        return handleUrl(u != null ? u.toString() : null);
                    }
                    @SuppressWarnings("deprecation")
                    @Override
                    public boolean shouldOverrideUrlLoading(WebView v, String url) {
                        return handleUrl(url);
                    }
                    @Override
                    public void onPageStarted(WebView v, String url, android.graphics.Bitmap favicon) {
                        if (!handled && url != null && !url.isEmpty() && !"about:blank".equalsIgnoreCase(url)) {
                            handleUrl(url);
                        }
                    }
                    @Override
                    public void onPageFinished(WebView v, String url) {
                        if (!handled && (url == null || !"about:blank".equalsIgnoreCase(url))) {
                            handled = true;
                            disposePopupProxy(popupProxy, timeoutTask[0]);
                        }
                    }
                    @Override
                    public void onReceivedError(WebView v, WebResourceRequest req, WebResourceError err) {
                        if (!handled && req != null && req.isForMainFrame()) {
                            handled = true;
                            disposePopupProxy(popupProxy, timeoutTask[0]);
                        }
                    }
                    @SuppressWarnings("deprecation")
                    @Override
                    public void onReceivedError(WebView v, int errorCode, String description, String failingUrl) {
                        if (!handled) {
                            handled = true;
                            disposePopupProxy(popupProxy, timeoutTask[0]);
                        }
                    }
                });
                WebView.WebViewTransport transport = (WebView.WebViewTransport) resultMsg.obj;
                transport.setWebView(popupProxy);
                resultMsg.sendToTarget();
                return true;
            }
        });
        web.setOutlineProvider(new ViewOutlineProvider() {
            @Override
            public void getOutline(View view, Outline outline) {
                outline.setRoundRect(0, 0, view.getWidth(), view.getHeight(), radiusPx);
            }
        });
        clip.addView(web, new FrameLayout.LayoutParams(widthPx, heightPx));
        root.addView(clip, 0, new FrameLayout.LayoutParams(widthPx, heightPx));
        return true;
    }

    public final class MessageBridge {
        @JavascriptInterface
        public void postMessage(String message) {
            enqueue(MESSAGE, message, false);
        }
    }

    private static String decode(byte[] text) {
        return new String(text, StandardCharsets.UTF_8);
    }

    private void enqueue(int type, String text, boolean flag) {
        if (text != null && text.length() > MAX_TEXT) return;
        byte[] bytes = text == null ? null : text.getBytes(StandardCharsets.UTF_8);
        if (bytes != null && bytes.length > MAX_TEXT) return;
        synchronized (events) {
            if (closed) return;
            if (events.size() == MAX_PENDING_EVENTS) events.removeFirst();
            events.addLast(new Event(type, bytes, flag));
        }
    }

    // SDL calls this from the portal's owning thread.
    public void drainEvents(long handle) {
        for (int i = 0; i < MAX_PENDING_EVENTS; ++i) {
            Event event;
            synchronized (events) {
                event = events.pollFirst();
            }
            if (event == null) return;
            switch (event.type) {
                case MESSAGE: nativeOnWebMessage(handle, event.text); break;
                case TITLE: nativeOnTitleChanged(handle, event.text); break;
                case LOADING: nativeOnLoadingChanged(handle, event.flag); break;
                case SOURCE: nativeOnSourceChanged(handle, event.text); break;
                default: break;
            }
        }
    }

    private boolean onUi(Runnable operation) {
        if (closed) return false;
        activity.runOnUiThread(() -> {
            if (!closed && web != null) operation.run();
        });
        return true;
    }

    private void disposePopupProxy(WebView popupProxy, Runnable timeoutTask) {
        if (timeoutTask != null) {
            uiHandler.removeCallbacks(timeoutTask);
        }
        if (popupProxy == null || !pendingPopups.remove(popupProxy)) {
            return;
        }
        try {
            popupProxy.stopLoading();
            popupProxy.setWebViewClient(new WebViewClient());
            popupProxy.setWebChromeClient(null);
            popupProxy.destroy();
        } catch (Throwable ignored) {
        }
    }

    public void destroyPortal() {
        synchronized (handleLock) {
            closed = true;
            nativeHandle = 0L;
        }
        synchronized (events) {
            events.clear();
        }
        activity.runOnUiThread(() -> {
            uiHandler.removeCallbacksAndMessages(null);
            for (WebView popup : new ArrayList<>(pendingPopups)) {
                disposePopupProxy(popup, null);
            }
            pendingPopups.clear();
            if (clip != null && clip.getParent() instanceof FrameLayout) {
                ((FrameLayout) clip.getParent()).removeView(clip);
            }
            if (web != null) {
                web.stopLoading();
                web.removeJavascriptInterface("inlay");
                clip.removeView(web);
                web.destroy();
                web = null;
            }
            clip = null;
        });
    }

    public boolean loadUrl(byte[] url) {
        return onUi(() -> web.loadUrl(decode(url)));
    }

    public boolean loadHtml(byte[] html) {
        return onUi(() -> web.loadDataWithBaseURL(null, decode(html), "text/html", "UTF-8", null));
    }

    public void setBounds(float x, float y, float width, float height, float cx, float cy, float cw, float ch) {
        onUi(() -> {
            boolean visible = cw > 0 && ch > 0 && width > 0 && height > 0;
            clip.setVisibility(visible ? View.VISIBLE : View.GONE);
            if (!visible) return;
            float d = displayDensity();
            int outerW = Math.round(cw * d);
            int outerH = Math.round(ch * d);
            int outerX = Math.round(cx * d);
            int outerY = Math.round(cy * d);
            FrameLayout.LayoutParams outer = new FrameLayout.LayoutParams(outerW, outerH);
            outer.leftMargin = outerX;
            outer.topMargin = outerY;
            clip.setLayoutParams(outer);
            FrameLayout.LayoutParams inner = new FrameLayout.LayoutParams(Math.round(width * d), Math.round(height * d));
            inner.leftMargin = Math.round((x - cx) * d);
            inner.topMargin = Math.round((y - cy) * d);
            web.setLayoutParams(inner);
        });
    }

    public void setCornerRadius(float value) {
        onUi(() -> {
            float d = displayDensity();
            radiusPx = value > 0.0f ? value * d : 0.0f;
            web.setClipToOutline(radiusPx > 0.0f);
            web.invalidateOutline();
        });
    }

    public boolean evalScript(byte[] script) {
        return onUi(() -> web.evaluateJavascript(decode(script), null));
    }

    public boolean addInitScript(byte[] script) {
        return documentStart && onUi(() -> WebViewCompat.addDocumentStartJavaScript(
                web, decode(script), Collections.singleton("*")));
    }

    public boolean navAction(int action) {
        if (action < 0 || action > 2) return false;
        return onUi(() -> {
            switch (action) {
                case 0: web.goBack(); break;
                case 1: web.goForward(); break;
                case 2: web.reload(); break;
                default: break;
            }
        });
    }

    public boolean canNavigate(boolean next) {
        return next ? forward : back;
    }

    public boolean setZoom(float zoom) {
        return onUi(() -> {
            if (zoomFactor != zoom) {
                web.zoomBy(zoom / zoomFactor);
                zoomFactor = zoom;
            }
        });
    }

    public boolean postMessage(byte[] message) {
        return onUi(() -> web.evaluateJavascript(
                "window.dispatchEvent(new MessageEvent('message',{data:JSON.parse("
                + JSONObject.quote(decode(message)) + ")}))", null));
    }

    private static native int nativeOnNavCheck(long handle, byte[] url, boolean popup);
    private static native boolean nativeOnPermCheck(long handle, byte[] origin, byte[] kind);
    private static native void nativeOnWebMessage(long handle, byte[] message);
    private static native void nativeOnTitleChanged(long handle, byte[] title);
    private static native void nativeOnLoadingChanged(long handle, boolean loading);
    private static native void nativeOnSourceChanged(long handle, byte[] url);
}
