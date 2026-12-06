package org.inlay;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.Outline;
import android.os.Build;
import android.view.View;
import android.view.ViewOutlineProvider;
import android.widget.FrameLayout;
import android.webkit.JavascriptInterface;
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
import java.util.Collections;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;

public final class InlayPortalHost {
    private static final int MAX_PENDING_EVENTS = 128;
    private static final int MAX_TEXT = 256 * 1024;
    private static final int NAV = 0, MESSAGE = 1, TITLE = 2, LOADING = 3, SOURCE = 4;
    private static String processProfile;

    private final Activity activity;
    private final ArrayDeque<Event> events = new ArrayDeque<>();
    private FrameLayout clip;
    private WebView web;
    private boolean documentStart;
    private volatile boolean back, forward, closed;
    private long navigationGeneration;
    private float radius;
    private float zoomFactor = 1.0f;

    private static final class Event {
        final int type;
        final byte[] text;
        final boolean flag;
        final long generation;

        Event(int type, byte[] text, boolean flag, long generation) {
            this.type = type;
            this.text = text;
            this.flag = flag;
            this.generation = generation;
        }
    }

    private InlayPortalHost(Activity activity) {
        this.activity = activity;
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
        clip = new FrameLayout(activity);
        clip.setVisibility(View.GONE);
        web = new WebView(activity);
        web.getSettings().setJavaScriptEnabled(true);
        web.getSettings().setDomStorageEnabled(domStorage);
        web.getSettings().setAllowFileAccess(false);
        web.getSettings().setAllowContentAccess(false);
        if (transparent) web.setBackgroundColor(Color.TRANSPARENT);
        web.addJavascriptInterface(new MessageBridge(), "inlay");
        documentStart = WebViewFeature.isFeatureSupported(WebViewFeature.DOCUMENT_START_SCRIPT);
        web.setWebViewClient(new WebViewClient() {
            @Override
            public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                if (!request.isForMainFrame()) return false;
                if ("GET".equals(request.getMethod())) requestNavigation(request.getUrl().toString());
                return true;
            }

            @SuppressWarnings("deprecation")
            @Override
            public boolean shouldOverrideUrlLoading(WebView view, String url) {
                requestNavigation(url);
                return true;
            }

            @Override
            public void onPageStarted(WebView view, String url, android.graphics.Bitmap icon) {
                enqueue(LOADING, null, true, 0);
            }

            @Override
            public void doUpdateVisitedHistory(WebView view, String url, boolean reload) {
                back = view.canGoBack();
                forward = view.canGoForward();
                enqueue(SOURCE, url, false, 0);
            }

            @Override
            public void onPageFinished(WebView view, String url) {
                enqueue(LOADING, null, false, 0);
            }

            @Override
            public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
                if (request.isForMainFrame()) enqueue(LOADING, null, false, 0);
            }
        });
        web.setWebChromeClient(new WebChromeClient() {
            @Override
            public void onReceivedTitle(WebView view, String title) {
                enqueue(TITLE, title, false, 0);
            }
        });
        web.setOutlineProvider(new ViewOutlineProvider() {
            @Override
            public void getOutline(View view, Outline outline) {
                outline.setRoundRect(0, 0, view.getWidth(), view.getHeight(), radius);
            }
        });
        clip.addView(web, new FrameLayout.LayoutParams(width, height));
        root.addView(clip, 0, new FrameLayout.LayoutParams(width, height));
        return true;
    }

    public final class MessageBridge {
        @JavascriptInterface
        public void postMessage(String message) {
            enqueue(MESSAGE, message, false, 0);
        }
    }

    private static String decode(byte[] text) {
        return new String(text, StandardCharsets.UTF_8);
    }

    private void enqueue(int type, String text, boolean flag, long generation) {
        if (text != null && text.length() > MAX_TEXT) return;
        byte[] bytes = text == null ? null : text.getBytes(StandardCharsets.UTF_8);
        if (bytes != null && bytes.length > MAX_TEXT) return;
        synchronized (events) {
            if (closed) return;
            if (events.size() == MAX_PENDING_EVENTS) events.removeFirst();
            events.addLast(new Event(type, bytes, flag, generation));
        }
    }

    private void requestNavigation(String url) {
        enqueue(NAV, url, false, ++navigationGeneration);
    }

    // SDL calls this from the portal's owning thread. The UI thread never waits for a decision.
    public void drainEvents(long handle) {
        for (int i = 0; i < MAX_PENDING_EVENTS; ++i) {
            Event event;
            synchronized (events) {
                event = events.pollFirst();
            }
            if (event == null) return;
            switch (event.type) {
                case NAV:
                    if (nativeOnNavCheck(handle, event.text, event.flag)) {
                        onUi(() -> {
                            if (event.generation == navigationGeneration) web.loadUrl(decode(event.text));
                        });
                    }
                    break;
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

    public void destroyPortal() {
        synchronized (events) {
            closed = true;
            events.clear();
        }
        activity.runOnUiThread(() -> {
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
        return onUi(() -> {
            ++navigationGeneration;
            web.loadUrl(decode(url));
        });
    }

    public boolean loadHtml(byte[] html) {
        return onUi(() -> {
            ++navigationGeneration;
            web.loadDataWithBaseURL(null, decode(html), "text/html", "UTF-8", null);
        });
    }

    public void setBounds(float x, float y, float width, float height, float cx, float cy, float cw, float ch) {
        onUi(() -> {
            boolean visible = cw > 0 && ch > 0 && width > 0 && height > 0;
            clip.setVisibility(visible ? View.VISIBLE : View.GONE);
            if (!visible) return;
            FrameLayout.LayoutParams outer = new FrameLayout.LayoutParams(Math.round(cw), Math.round(ch));
            outer.leftMargin = Math.round(cx);
            outer.topMargin = Math.round(cy);
            clip.setLayoutParams(outer);
            FrameLayout.LayoutParams inner = new FrameLayout.LayoutParams(Math.round(width), Math.round(height));
            inner.leftMargin = Math.round(x - cx);
            inner.topMargin = Math.round(y - cy);
            web.setLayoutParams(inner);
        });
    }

    public void setCornerRadius(float value) {
        onUi(() -> {
            radius = value;
            web.setClipToOutline(value > 0);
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
            ++navigationGeneration;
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

    private static native boolean nativeOnNavCheck(long handle, byte[] url, boolean popup);
    private static native void nativeOnWebMessage(long handle, byte[] message);
    private static native void nativeOnTitleChanged(long handle, byte[] title);
    private static native void nativeOnLoadingChanged(long handle, boolean loading);
    private static native void nativeOnSourceChanged(long handle, byte[] url);
}
