#import <Foundation/Foundation.h>
#include "inlay_net_internal.h"
#include <cstring>
#include <cstdio>

@interface InlayNetDelegate : NSObject <NSURLSessionDataDelegate, NSURLSessionWebSocketDelegate>
@property(nonatomic, assign) NetRequest* request;
@property(nonatomic, assign) SDL_Semaphore* drained;
@property(nonatomic, assign) SDL_AtomicInt* done;
@property(nonatomic, assign) unsigned redirects;
@end

static void receive_message(NSURLSessionWebSocketTask* task, NetRequest* r)
    API_AVAILABLE(macos(10.15), ios(13.0));
static void receive_message(NSURLSessionWebSocketTask* task, NetRequest* r) {
    [task receiveMessageWithCompletionHandler:^(NSURLSessionWebSocketMessage* message, NSError* error) {
      if (error || !message || SDL_GetAtomicInt(&r->cancelled))
          return;
      NSData* data = message.type == NSURLSessionWebSocketMessageTypeString
                         ? [message.string dataUsingEncoding:NSUTF8StringEncoding]
                         : message.data;
      if (inlay_net_emit(r, message.type == NSURLSessionWebSocketMessageTypeString ? NetText : NetBinary,
                         data.bytes, data.length))
          receive_message(task, r);
      else
          [task cancel];
    }];
}
@implementation InlayNetDelegate
- (void)URLSession:(NSURLSession*)session didBecomeInvalidWithError:(NSError*)error {
    (void)session;
    (void)error;
    SDL_SignalSemaphore(self.drained);
}
- (void)URLSession:(NSURLSession*)session
                          task:(NSURLSessionTask*)task
    willPerformHTTPRedirection:(NSHTTPURLResponse*)response
                    newRequest:(NSURLRequest*)req
             completionHandler:(void (^)(NSURLRequest*))complete {
    (void)session;
    (void)task;
    const bool ok =
        ++_redirects <= 20 && !_request->websocket &&
        inlay_net_redirect(_request, req.URL.absoluteString.UTF8String, uint32_t(response.statusCode));
    complete(ok ? req : nil);
    if (!ok)
        [task cancel];
}
- (void)URLSession:(NSURLSession*)session
              dataTask:(NSURLSessionDataTask*)task
    didReceiveResponse:(NSURLResponse*)response
     completionHandler:(void (^)(NSURLSessionResponseDisposition))complete {
    (void)session;
    (void)task;
    NSHTTPURLResponse* http = (NSHTTPURLResponse*)response;
    NSMutableString* lines = [NSMutableString stringWithFormat:@"%ld\n", (long)http.statusCode];
    for (NSString* key in http.allHeaderFields)
        [lines appendFormat:@"%@: %@\n", key, http.allHeaderFields[key]];
    NSData* data = [lines dataUsingEncoding:NSUTF8StringEncoding];
    complete(inlay_net_emit(_request, NetHeaders, data.bytes, data.length) ? NSURLSessionResponseAllow
                                                                           : NSURLSessionResponseCancel);
}
- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task didReceiveData:(NSData*)data {
    (void)session;
    const auto* p = static_cast<const uint8_t*>(data.bytes);
    size_t left = data.length;
    while (left) {
        size_t n = SDL_min(left, size_t(16384));
        if (!inlay_net_emit(_request, NetBody, p, n)) {
            [task cancel];
            break;
        }
        p += n;
        left -= n;
    }
}
- (void)URLSession:(NSURLSession*)session
          webSocketTask:(NSURLSessionWebSocketTask*)task
    didOpenWithProtocol:(NSString*)protocol API_AVAILABLE(macos(10.15), ios(13.0)) {
    (void)session;
    (void)protocol;
    if (inlay_net_emit(_request, NetOpen, nullptr, 0))
        receive_message(task, _request);
}
- (void)URLSession:(NSURLSession*)session
       webSocketTask:(NSURLSessionWebSocketTask*)task
    didCloseWithCode:(NSURLSessionWebSocketCloseCode)code
              reason:(NSData*)reason API_AVAILABLE(macos(10.15), ios(13.0)) {
    (void)session;
    (void)task;
    (void)reason;
    char text[16];
    int n = std::snprintf(text, sizeof(text), "%ld", (long)code);
    inlay_net_emit(_request, NetClose, text, size_t(n));
    SDL_SetAtomicInt(_done, 1);
}
- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error {
    (void)session;
    (void)task;
    if (error) {
        const char* msg = error.localizedDescription.UTF8String;
        inlay_net_emit(_request, NetError, msg, std::strlen(msg));
    } else if (!_request->websocket)
        inlay_net_emit(_request, NetEnd, nullptr, 0);
    SDL_SetAtomicInt(_done, 1);
}
@end

void inlay_net_transfer(NetRequest* r) {
    @autoreleasepool {
        InlayNetDelegate* delegate = [InlayNetDelegate new];
        SDL_AtomicInt done{};
        delegate.request = r;
        delegate.done = &done;
        delegate.drained = SDL_CreateSemaphore(0);
        if (!delegate.drained) {
            inlay_net_emit(r, NetError, "out of memory", 13);
            return;
        }
        NSURLSessionConfiguration* config = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        config.HTTPCookieStorage = nil;
        config.URLCredentialStorage = nil;
        config.URLCache = nil;
        config.timeoutIntervalForRequest = r->net->policy.timeout_ms / 1000.;
        NSURLSession* session = [NSURLSession sessionWithConfiguration:config
                                                              delegate:delegate
                                                         delegateQueue:nil];
        NSMutableURLRequest* request =
            [NSMutableURLRequest requestWithURL:[NSURL URLWithString:[NSString stringWithUTF8String:r->url]]];
        request.HTTPMethod = [NSString stringWithUTF8String:r->method];
        if (r->bytes)
            request.HTTPBody = [NSData dataWithBytes:r->body length:r->bytes];
        NSString* headers = [NSString stringWithUTF8String:r->headers];
        for (NSString* line in [headers componentsSeparatedByString:@"\r\n"]) {
            NSRange sep = [line rangeOfString:@":"];
            if (sep.location != NSNotFound)
                [request setValue:[[line substringFromIndex:sep.location + 1]
                                      stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]]
                    forHTTPHeaderField:[line substringToIndex:sep.location]];
        }
        NSURLSessionTask* task = nil;
        if (r->websocket) {
            if (@available(macOS 10.15, iOS 13.0, *))
                task = [session webSocketTaskWithRequest:request];
        } else
            task = [session dataTaskWithRequest:request];
        if (!task)
            inlay_net_emit(r, NetError, "transport unavailable", 21);
        [task resume];
        while (task && !SDL_GetAtomicInt(&done) && !SDL_GetAtomicInt(&r->cancelled)) {
            @autoreleasepool {
                if (r->websocket) {
                    if (@available(macOS 10.15, iOS 13.0, *)) {
                        auto* ws = (NSURLSessionWebSocketTask*)task;
                        if (auto* item = inlay_net_pop_send(r)) {
                            if (item->kind == 3) {
                                const unsigned code = unsigned(item->data()[0]) * 256 + item->data()[1];
                                [ws cancelWithCloseCode:(NSURLSessionWebSocketCloseCode)code
                                                 reason:[NSData dataWithBytes:item->data() + 2
                                                                       length:item->bytes - 2]];
                            } else {
                                NSData* d = [NSData dataWithBytes:item->data() length:item->bytes];
                                NSURLSessionWebSocketMessage* msg =
                                    item->kind == 1
                                        ? [[NSURLSessionWebSocketMessage alloc]
                                              initWithString:[[NSString alloc]
                                                                 initWithData:d
                                                                     encoding:NSUTF8StringEncoding]]
                                        : [[NSURLSessionWebSocketMessage alloc] initWithData:d];
                                [ws sendMessage:msg
                                    completionHandler:^(NSError* error) {
                                      if (error)
                                          [ws cancel];
                                    }];
                            }
                            SDL_free(item);
                        }
                    }
                }
            }
            SDL_Delay(5);
        }
        [session invalidateAndCancel];
        SDL_WaitSemaphore(delegate.drained);
        SDL_DestroySemaphore(delegate.drained);
    }
}
