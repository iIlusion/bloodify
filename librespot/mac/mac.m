// What librespot asks of macOS: HTTPS through URLSession, one entry in the Keychain, the system's version.
// Every call takes plain bytes; a request is a handle that its owner must drop.
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

// How many requests are under way.
static _Atomic int64_t under_way;

@interface BMRequest : NSObject <NSURLSessionDataDelegate>
@property(nonatomic, strong) NSURLSessionDataTask *task;
@end

@implementation BMRequest {
@public
    NSCondition *lock;
    NSMutableData *data; // what came and was not taken yet, from `taken` on
    NSUInteger taken;
    NSHTTPURLResponse *response;
    NSString *why;
    BOOL done;
}
- (instancetype)init {
    if ((self = [super init])) {
        lock = [NSCondition new];
        data = [NSMutableData new];
    }
    return self;
}
// A redirect is an answer like any other: the sign-in in the headers must not travel to another host.
- (void)URLSession:(NSURLSession *)s task:(NSURLSessionTask *)t willPerformHTTPRedirection:(NSHTTPURLResponse *)r
        newRequest:(NSURLRequest *)n completionHandler:(void (^)(NSURLRequest *))go {
    go(nil);
}
- (void)URLSession:(NSURLSession *)s dataTask:(NSURLSessionDataTask *)t didReceiveResponse:(NSURLResponse *)r
        completionHandler:(void (^)(NSURLSessionResponseDisposition))go {
    [lock lock];
    if ([r isKindOfClass:[NSHTTPURLResponse class]]) response = (NSHTTPURLResponse *)r;
    [lock broadcast];
    [lock unlock];
    go(NSURLSessionResponseAllow);
}
- (void)URLSession:(NSURLSession *)s dataTask:(NSURLSessionDataTask *)t didReceiveData:(NSData *)d {
    [lock lock];
    [data appendData:d];
    [lock broadcast];
    [lock unlock];
}
- (void)URLSession:(NSURLSession *)s task:(NSURLSessionTask *)t didCompleteWithError:(NSError *)e {
    [lock lock];
    // The code and Apple's own sentence; never the address, which may hold a pass.
    if (e) why = [NSString stringWithFormat:@"%@ (%@ %ld)", e.localizedDescription, e.domain, (long)e.code];
    done = YES;
    under_way--;
    [lock broadcast];
    [lock unlock];
}
@end

static NSURLSession *shared(void) {
    static NSURLSession *s;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        // Ephemeral: no cookies, no cache and no passwords on the disk.
        NSURLSessionConfiguration *c = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        c.HTTPCookieStorage = nil;
        c.HTTPShouldSetCookies = NO;
        c.URLCache = nil;
        c.URLCredentialStorage = nil;
        c.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        s = [NSURLSession sessionWithConfiguration:c delegate:nil delegateQueue:nil];
    });
    return s;
}

static NSString *text(const uint8_t *p, size_t n) {
    return [[NSString alloc] initWithBytes:p ? (const void *)p : "" length:n encoding:NSUTF8StringEncoding];
}

static BMRequest *of(uint64_t h) { return (__bridge BMRequest *)(void *)(uintptr_t)h; }

static size_t give(NSString *s, uint8_t *out, size_t cap) {
    NSData *d = [s dataUsingEncoding:NSUTF8StringEncoding];
    size_t n = d.length < cap ? d.length : 0;
    memcpy(out, d.bytes, n);
    return n;
}

// Headers are lines of "Name: value". 0 when the address can not be read.
uint64_t bm_http_start(const uint8_t *method, size_t mn, const uint8_t *url, size_t un, const uint8_t *headers, size_t hn,
                       const uint8_t *body, size_t bn, uint32_t timeout_ms, int32_t gentle) {
    @autoreleasepool {
        NSString *address = text(url, un);
        NSURL *u = address ? [NSURL URLWithString:address] : nil;
        if (!u || !u.host) return 0;
        NSMutableURLRequest *r = [NSMutableURLRequest requestWithURL:u];
        r.HTTPMethod = text(method, mn);
        r.timeoutInterval = timeout_ms / 1000.0;
        for (NSString *line in [text(headers, hn) componentsSeparatedByString:@"\n"]) {
            NSRange c = [line rangeOfString:@": "];
            if (c.location != NSNotFound)
                [r setValue:[line substringFromIndex:c.location + 2] forHTTPHeaderField:[line substringToIndex:c.location]];
        }
        if (bn) r.HTTPBody = [NSData dataWithBytes:body length:bn];
        BMRequest *q = [BMRequest new];
        q.task = [shared() dataTaskWithRequest:r];
        q.task.delegate = q;
        if (gentle) q.task.priority = NSURLSessionTaskPriorityLow;
        under_way++;
        [q.task resume];
        return (uint64_t)(uintptr_t)CFBridgingRetain(q);
    }
}

int64_t bm_http_under_way(void) { return under_way; }

// 0 running, 1 done, 2 failed. Bytes may still wait to be taken after the end.
int32_t bm_http_state(uint64_t h) {
    BMRequest *q = of(h);
    [q->lock lock];
    int32_t s = !q->done ? 0 : q->why ? 2 : 1;
    [q->lock unlock];
    return s;
}

// The status, 0 before the answer began.
int32_t bm_http_status(uint64_t h) {
    BMRequest *q = of(h);
    [q->lock lock];
    int32_t s = q->response ? (int32_t)q->response.statusCode : 0;
    [q->lock unlock];
    return s;
}

size_t bm_http_header(uint64_t h, const uint8_t *name, size_t nn, uint8_t *out, size_t cap) {
    @autoreleasepool {
        BMRequest *q = of(h);
        [q->lock lock];
        NSString *v = [q->response valueForHTTPHeaderField:text(name, nn)];
        [q->lock unlock];
        return v ? give(v, out, cap) : 0;
    }
}

size_t bm_http_why(uint64_t h, uint8_t *out, size_t cap) {
    @autoreleasepool {
        BMRequest *q = of(h);
        [q->lock lock];
        NSString *v = q->why;
        [q->lock unlock];
        return v ? give(v, out, cap) : 0;
    }
}

// Hands over what has come, at most `cap` bytes.
size_t bm_http_take(uint64_t h, uint8_t *out, size_t cap) {
    @autoreleasepool {
        BMRequest *q = of(h);
        [q->lock lock];
        size_t n = q->data.length - q->taken;
        if (n > cap) n = cap;
        if (n) memcpy(out, (const uint8_t *)q->data.bytes + q->taken, n);
        q->taken += n;
        if (q->taken == q->data.length) {
            q->data.length = 0;
            q->taken = 0;
        }
        [q->lock unlock];
        return n;
    }
}

// For a range, stop on a non-206 status. With n == 0 wait for completion.
static BOOL needs_bytes(BMRequest *q, uint64_t n, BOOL range) {
    if (n == 0) return !q->done;
    NSInteger status = q->response.statusCode;
    return !q->done && q->data.length - q->taken < n && (!range || !status || status == 206);
}
static BOOL wait_for_bytes(uint64_t h, uint64_t n, uint32_t ms, BOOL range) {
    @autoreleasepool {
        BMRequest *q = of(h);
        NSDate *until = [NSDate dateWithTimeIntervalSinceNow:ms / 1000.0];
        [q->lock lock];
        while (needs_bytes(q, n, range))
            if (![q->lock waitUntilDate:until]) break;
        BOOL pending = needs_bytes(q, n, range);
        [q->lock unlock];
        return pending;
    }
}

void bm_http_wait(uint64_t h, uint32_t ms) {
    wait_for_bytes(h, 1, ms, NO);
}
int32_t bm_http_pending(uint64_t h, uint64_t n, uint32_t ms) {
    return wait_for_bytes(h, n, ms, YES);
}

void bm_http_drop(uint64_t h) {
    @autoreleasepool {
        BMRequest *q = CFBridgingRelease((void *)(uintptr_t)h);
        [q.task cancel];
    }
}

// A WebSocket: whole text messages in, whole text messages out.
@interface BMLine : NSObject <NSURLSessionWebSocketDelegate>
@property(nonatomic, strong) NSURLSessionWebSocketTask *task;
@end

@implementation BMLine {
@public
    NSCondition *lock;
    NSMutableArray<NSData *> *messages;
    NSDate *heard; // the last sign of life
    BOOL done;
}
- (instancetype)init {
    if ((self = [super init])) {
        lock = [NSCondition new];
        messages = [NSMutableArray new];
        heard = [NSDate date];
    }
    return self;
}
- (void)end {
    [lock lock];
    done = YES;
    [lock broadcast];
    [lock unlock];
}
- (void)listen {
    __weak BMLine *weak = self;
    [self.task receiveMessageWithCompletionHandler:^(NSURLSessionWebSocketMessage *m, NSError *e) {
        BMLine *me = weak;
        if (!me) return;
        if (e || !m) return [me end];
        NSData *d = m.type == NSURLSessionWebSocketMessageTypeString ? [m.string dataUsingEncoding:NSUTF8StringEncoding] : m.data;
        [me->lock lock];
        [me->messages addObject:d];
        me->heard = [NSDate date];
        [me->lock broadcast];
        [me->lock unlock];
        [me listen];
    }];
}
- (void)URLSession:(NSURLSession *)s task:(NSURLSessionTask *)t didCompleteWithError:(NSError *)e { [self end]; }
@end

static BMLine *line_of(uint64_t h) { return (__bridge BMLine *)(void *)(uintptr_t)h; }

uint64_t bm_ws_start(const uint8_t *url, size_t un) {
    @autoreleasepool {
        NSString *address = text(url, un);
        NSURL *u = address ? [NSURL URLWithString:address] : nil;
        if (!u || !u.host) return 0;
        BMLine *q = [BMLine new];
        q.task = [shared() webSocketTaskWithURL:u];
        q.task.maximumMessageSize = 16 << 20;
        q.task.delegate = q;
        [q.task resume];
        [q listen];
        return (uint64_t)(uintptr_t)CFBridgingRetain(q);
    }
}

// The size of the next message, -1 when none waits, -2 when none can come any more.
int64_t bm_ws_size(uint64_t h) {
    BMLine *q = line_of(h);
    [q->lock lock];
    int64_t n = q->messages.count ? (int64_t)q->messages[0].length : q->done ? -2 : -1;
    [q->lock unlock];
    return n;
}

size_t bm_ws_take(uint64_t h, uint8_t *out, size_t cap) {
    @autoreleasepool {
        BMLine *q = line_of(h);
        [q->lock lock];
        size_t n = 0;
        if (q->messages.count) {
            NSData *d = q->messages[0];
            n = d.length < cap ? d.length : cap;
            memcpy(out, d.bytes, n);
            [q->messages removeObjectAtIndex:0];
        }
        [q->lock unlock];
        return n;
    }
}

void bm_ws_send(uint64_t h, const uint8_t *p, size_t n) {
    @autoreleasepool {
        NSURLSessionWebSocketMessage *m = [[NSURLSessionWebSocketMessage alloc] initWithString:text(p, n)];
        BMLine *q = line_of(h);
        [q.task sendMessage:m completionHandler:^(NSError *e) { if (e) [q end]; }];
    }
}

// Asks for a sign of life, and tells how many milliseconds ago the last one was.
int64_t bm_ws_ping(uint64_t h, int32_t send) {
    @autoreleasepool {
        BMLine *q = line_of(h);
        if (send)
            [q.task sendPingWithPongReceiveHandler:^(NSError *e) {
                [q->lock lock];
                if (!e) q->heard = [NSDate date];
                [q->lock unlock];
            }];
        [q->lock lock];
        int64_t ms = (int64_t)(-[q->heard timeIntervalSinceNow] * 1000);
        [q->lock unlock];
        return ms;
    }
}

void bm_ws_drop(uint64_t h) {
    @autoreleasepool {
        BMLine *q = CFBridgingRelease((void *)(uintptr_t)h);
        [q.task cancelWithCloseCode:NSURLSessionWebSocketCloseCodeGoingAway reason:nil];
    }
}

static NSMutableDictionary *entry(const uint8_t *service, size_t sn, const uint8_t *account, size_t an) {
    return [@{(__bridge id)kSecClass : (__bridge id)kSecClassGenericPassword,
              (__bridge id)kSecAttrService : text(service, sn),
              (__bridge id)kSecAttrAccount : text(account, an)} mutableCopy];
}

// With `quiet`, macOS may not ask the person anything: it fails instead.
static void manners(int32_t quiet) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    SecKeychainSetUserInteractionAllowed(quiet ? false : true);
#pragma clang diagnostic pop
}

int32_t bm_key_set(const uint8_t *s, size_t sn, const uint8_t *a, size_t an, const uint8_t *d, size_t dn, int32_t quiet) {
    @autoreleasepool {
        manners(quiet);
        NSMutableDictionary *q = entry(s, sn, a, an);
        // Made anew, not changed: a newer build of us may replace an older one's entry without a question.
        OSStatus r = SecItemDelete((__bridge CFDictionaryRef)q);
        if (r != errSecSuccess && r != errSecItemNotFound) return r;
        q[(__bridge id)kSecValueData] = [NSData dataWithBytes:d length:dn];
        q[(__bridge id)kSecAttrLabel] = text(s, sn);
        return SecItemAdd((__bridge CFDictionaryRef)q, NULL);
    }
}

int32_t bm_key_get(const uint8_t *s, size_t sn, const uint8_t *a, size_t an, uint8_t *out, size_t cap, uint64_t *n, int32_t quiet) {
    @autoreleasepool {
        manners(quiet);
        NSMutableDictionary *q = entry(s, sn, a, an);
        q[(__bridge id)kSecReturnData] = @YES;
        q[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitOne;
        CFTypeRef found = NULL;
        OSStatus r = SecItemCopyMatching((__bridge CFDictionaryRef)q, &found);
        if (r != errSecSuccess) return r;
        NSData *d = CFBridgingRelease(found);
        if (d.length > cap) return errSecBufferTooSmall;
        memcpy(out, d.bytes, d.length);
        *n = d.length;
        return 0;
    }
}

int32_t bm_key_delete(const uint8_t *s, size_t sn, const uint8_t *a, size_t an, int32_t quiet) {
    @autoreleasepool {
        manners(quiet);
        return SecItemDelete((__bridge CFDictionaryRef)entry(s, sn, a, an));
    }
}

size_t bm_os_version(uint8_t *out, size_t cap) {
    size_t n = cap;
    if (sysctlbyname("kern.osproductversion", out, &n, NULL, 0) != 0) return 0;
    while (n && out[n - 1] == 0) n--;
    return n;
}

// ---- files that may go at any time

// One low-priority queue does all writing, making room and removing, in the order it was asked for.
static dispatch_queue_t disk_queue(void) {
    static dispatch_queue_t q;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        q = dispatch_queue_create("bloodify.songs", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    });
    return q;
}

@interface BMFile : NSObject
@end
@implementation BMFile {
@public
    int fd;
    NSString *folder, *name;
    uint64_t most;
    uint64_t own; // what it takes up itself
    _Atomic int64_t waiting; // bytes on their way to the disk
    _Atomic bool refused;    // full, or not to be written
}
- (void)dealloc { if (fd >= 0) close(fd); }
@end

static BMFile *file_of(uint64_t h) { return (__bridge BMFile *)(void *)(uintptr_t)h; }

// Only these are ours: 40 digits and an ending.
static BOOL is_ours(const char *n) {
    return strlen(n) == 45 && strspn(n, "0123456789abcdef") == 40 && (!strcmp(n + 40, ".song") || !strcmp(n + 40, ".fact") || !strcmp(n + 40, ".temp"));
}

typedef struct { char name[46]; uint64_t size; struct timespec used; } Kept;

static int older(const void *a, const void *b) {
    const Kept *x = a, *y = b;
    if (x->used.tv_sec != y->used.tv_sec) return x->used.tv_sec < y->used.tv_sec ? -1 : 1;
    return x->used.tv_nsec < y->used.tv_nsec ? -1 : x->used.tv_nsec > y->used.tv_nsec;
}

// What the folder takes up on the disk. With `most`, the files used longest ago are removed until it is below that, but
// not `spare`, which will take up `own` bytes.
// The system tells the blocks only some seconds after writing, and gives such small files no holes.
static uint64_t cost(const struct stat *s) { return MAX((uint64_t)s->st_blocks * 512, (uint64_t)s->st_size); }

static uint64_t look(NSString *folder, uint64_t most, NSString *spare, uint64_t own) {
    DIR *d = opendir(folder.fileSystemRepresentation);
    if (!d) return 0;
    Kept *all = NULL;
    size_t n = 0, room = 0;
    uint64_t sum = 0;
    for (struct dirent *e; (e = readdir(d));) {
        struct stat s;
        if (!is_ours(e->d_name) || fstatat(dirfd(d), e->d_name, &s, AT_SYMLINK_NOFOLLOW) || !S_ISREG(s.st_mode)) continue;
        if (n == room) {
            Kept *more = realloc(all, (room = room * 2 + 64) * sizeof(Kept));
            if (!more) break;
            all = more;
        }
        strcpy(all[n].name, e->d_name);
        all[n].size = spare && !strcmp(spare.UTF8String, e->d_name) ? own : cost(&s);
        all[n].used = s.st_mtimespec;
        sum += all[n++].size;
    }
    if (sum > most) {
        qsort(all, n, sizeof(Kept), older);
        for (size_t i = 0; i < n && sum > most; i++) {
            if (spare && !strcmp(spare.UTF8String, all[i].name)) continue;
            if (!unlinkat(dirfd(d), all[i].name, 0)) sum -= all[i].size;
        }
    }
    free(all);
    closedir(d);
    return sum;
}

static BOOL make_folder(NSString *folder) {
    NSFileManager *m = NSFileManager.defaultManager;
    if (![m fileExistsAtPath:folder]) {
        if (![m createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:@{NSFilePosixPermissions : @0700} error:nil]) return NO;
    }
    [[NSURL fileURLWithPath:folder isDirectory:YES] setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
    return YES;
}

// Opens or makes a file; 0 when that can not be. `afresh` puts a new one in its place.
uint64_t bm_disk_open(const uint8_t *folder, size_t fn, const uint8_t *name, size_t nn, uint64_t most, int32_t afresh) {
    @autoreleasepool {
        BMFile *f = [BMFile new];
        f->fd = -1;
        f->folder = text(folder, fn);
        f->name = text(name, nn);
        f->most = most;
        if (!f->folder.length || !f->name || !is_ours(f->name.UTF8String)) return 0;
        if (!make_folder(f->folder)) return 0;
        const char *path = [f->folder stringByAppendingPathComponent:f->name].fileSystemRepresentation;
        if (afresh) unlink(path);
        f->fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (f->fd < 0) return 0;
        futimens(f->fd, NULL); // used now
        struct stat s;
        f->own = fstat(f->fd, &s) ? 0 : cost(&s);
        return (uint64_t)(uintptr_t)CFBridgingRetain(f);
    }
}

uint64_t bm_disk_length(uint64_t h) {
    struct stat s;
    return fstat(file_of(h)->fd, &s) ? 0 : (uint64_t)s.st_size;
}

// 1 when all of `out` was filled.
int32_t bm_disk_get(uint64_t h, uint64_t at, uint8_t *out, size_t n) {
    size_t got = 0;
    while (got < n) {
        ssize_t k = pread(file_of(h)->fd, out + got, n - got, (off_t)(at + got));
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return 0;
        got += (size_t)k;
    }
    return 1;
}

static BOOL put_all(int fd, NSData *d, uint64_t at) {
    size_t done = 0;
    while (done < d.length) {
        ssize_t k = pwrite(fd, (const uint8_t *)d.bytes + done, d.length - done, (off_t)(at + done));
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return NO;
        done += (size_t)k;
    }
    return YES;
}

// Writes `data`, and after it `mark`, which says that the data is there. 0 when it takes no more just now.
int32_t bm_disk_put(uint64_t h, uint64_t at, const uint8_t *data, size_t n, uint64_t mark_at, const uint8_t *mark, size_t mn) {
    @autoreleasepool {
        BMFile *f = file_of(h);
        if (f->refused || f->waiting > (1 << 20)) return 0;
        NSData *d = [NSData dataWithBytes:data length:n], *m = [NSData dataWithBytes:mark length:mn];
        f->waiting += (int64_t)n;
        dispatch_async(disk_queue(), ^{
            // Another program may fill the folder too, so it is counted anew every four megabytes.
            static uint64_t used, since;
            static NSString *where;
            uint64_t margin = MIN(f->most / 8, 8u << 20);
            // It ends after this piece at the least.
            uint64_t own = MAX(f->own, (at + n + 16383) / 16384 * 16384), more = own - f->own;
            if (!f->refused && (![where isEqual:f->folder] || since >= (4 << 20) || used + more > f->most - margin)) {
                uint64_t all = look(f->folder, f->most - margin, f->name, own);
                used = all > more ? all - more : 0;
                since = 0;
                where = f->folder;
                struct statfs s;
                struct stat here;
                BOOL low = fstat(f->fd, &here) || !here.st_nlink || // removed meanwhile
                           fstatfs(f->fd, &s) || (uint64_t)s.f_bavail * s.f_bsize < 500000000;
                if (low || used + more > f->most - margin) f->refused = YES;
            }
            if (!f->refused) {
                if (put_all(f->fd, d, at) && put_all(f->fd, m, mark_at)) {
                    used += more;
                    f->own = own;
                    since += n;
                } else f->refused = YES;
            }
            f->waiting -= (int64_t)n;
        });
        return 1;
    }
}

// 0 nothing is on its way, 1 something is, 2 it takes no more.
int32_t bm_disk_state(uint64_t h) { return file_of(h)->waiting ? 1 : file_of(h)->refused ? 2 : 0; }

// What is on its way still gets there.
void bm_disk_close(uint64_t h) {
    @autoreleasepool { (void)(BMFile *)CFBridgingRelease((void *)(uintptr_t)h); }
}

// A small file as a whole: 0 bytes when it is not there or larger than `cap`.
size_t bm_disk_note(const uint8_t *folder, size_t fn, const uint8_t *name, size_t nn, uint8_t *out, size_t cap) {
    @autoreleasepool {
        NSString *f = text(folder, fn), *n = text(name, nn);
        if (!f.length || !is_ours(n.UTF8String)) return 0;
        int fd = open([f stringByAppendingPathComponent:n].fileSystemRepresentation, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return 0;
        struct stat s;
        size_t got = 0;
        if (!fstat(fd, &s) && S_ISREG(s.st_mode) && s.st_size > 0 && (uint64_t)s.st_size <= cap) {
            ssize_t k = pread(fd, out, (size_t)s.st_size, 0);
            if (k == s.st_size) got = (size_t)k;
            futimes(fd, NULL); // used now
        }
        close(fd);
        return got;
    }
}

// Writes it later, and puts it in the old one's place only when it is whole.
void bm_disk_note_put(const uint8_t *folder, size_t fn, const uint8_t *name, size_t nn, const uint8_t *data, size_t n) {
    @autoreleasepool {
        NSString *f = text(folder, fn), *to = text(name, nn);
        if (!f.length || !is_ours(to.UTF8String)) return;
        NSData *d = [NSData dataWithBytes:data length:n];
        dispatch_async(disk_queue(), ^{
            if (!make_folder(f)) return;
            NSString *half = [f stringByAppendingPathComponent:[NSString stringWithFormat:@"%040x.temp", getpid()]];
            int fd = open(half.fileSystemRepresentation, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
            if (fd < 0) return;
            BOOL whole = put_all(fd, d, 0);
            close(fd);
            if (!whole || rename(half.fileSystemRepresentation, [f stringByAppendingPathComponent:to].fileSystemRepresentation)) unlink(half.fileSystemRepresentation);
        });
    }
}

uint64_t bm_disk_size(const uint8_t *folder, size_t fn) {
    @autoreleasepool { return look(text(folder, fn), UINT64_MAX, nil, 0); }
}

// Removes every song; open files stay readable until they are closed.
void bm_disk_clear(const uint8_t *folder, size_t fn) {
    @autoreleasepool {
        NSString *f = text(folder, fn);
        dispatch_sync(disk_queue(), ^{ look(f, 0, nil, 0); });
    }
}
