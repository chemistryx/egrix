#include "respond/incident.h"
#include "core/event.h"
#include "core/event_ring.h"
#include "core/logger.h"
#include "core/notify.h"
#include "core/proc_brief.h"
#include "core/queue.h"
#include "llm/analyze.h"
#include "llm/llm.h"
#include "llm/mask.h"
#include "web/view.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <json-c/json.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define EG_INCIDENT_TIMELINE 16 // 보고서에 남기는 같은 연결 이벤트 수
#define EG_INCIDENT_FILE_MAX (1024 * 1024)
#define EG_INCIDENT_SCAN_MAX 4096 // 시작 시 확인하는 보고서 파일 수
#define EG_INCIDENT_QUEUE_SIZE 16 // 분석 대기 보고서 수
#define EG_ENDPOINT_LEN (INET6_ADDRSTRLEN + 8)
#define EG_INCIDENT_PATH_LEN (PATH_MAX + 48) // 디렉터리 + 파일 이름

// kill 직전 대상 프로세스 (대응기 스레드 전용)
struct snapshot_proc {
    pid_t pid;
    int ok; // 정보 읽기 성공
    struct eg_proc_info info;
    char sockets[EG_INCIDENT_MAX_SOCKETS][EG_ENDPOINT_LEN]; // 원격 주소
    int n_sockets;
};

static struct snapshot_proc g_snap[EG_INCIDENT_MAX_PROCS];
static int g_n_snap;
static struct eg_conn_table g_table;
static struct eg_event_record g_timeline[EG_INCIDENT_TIMELINE];

// 보고서와 마지막으로 바뀐 변경 번호 (스트림 전송용)
struct item {
    json_object *obj;
    uint64_t seq;
};

// 최근 보고서 (오래된 순), 대응기와 웹 스레드 공유
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct item g_items[EG_INCIDENT_KEEP];
static int g_n_items;
static uint64_t g_next_id = 1;
static uint64_t g_seq; // 마지막 변경 번호

static char g_dir[PATH_MAX];
static int g_monitor;

// 분석 스레드 (LLM 사용 시)
static struct eg_queue g_queue; // 분석할 보고서 id
static pthread_t g_analyzer;
static int g_analyzing;

static void snapshot_sockets(const struct eg_inode_map *map,
                             struct snapshot_proc *sp);
static json_object *build_incident(uint64_t id, const struct eg_conn *c,
                                   const struct eg_proc_info *pi,
                                   const struct eg_judgement *j,
                                   const struct eg_incident_response *resp,
                                   const char *analysis_state);
static json_object *build_processes(const struct eg_incident_response *resp);
static json_object *build_response(const struct eg_conn *c,
                                   const struct eg_judgement *j,
                                   const struct eg_incident_response *resp);
static json_object *build_timeline(unsigned long inode);
static void store(json_object *obj);
static int save_file(uint64_t id, json_object *obj);
static void file_path(uint64_t id, char *buf, size_t size);
static int write_all(int fd, const char *buf, size_t len);
static int make_dirs(const char *dir);
static void load_all(void);
static int collect_ids(uint64_t *ids, int max);
static json_object *load_file(uint64_t id);
static int compare_ids(const void *a, const void *b);
static void *analyzer_main(void *arg);
static void set_analysis(uint64_t id, json_object *analysis,
                         const char *state);
static void note(enum eg_log_level level, json_object *obj, const char *fmt,
                 ...) __attribute__((format(printf, 3, 4)));
static void note_analysis(json_object *obj, json_object *analysis);
static const char *get_string(json_object *obj, const char *key);
static json_object *summarize(json_object *obj);
static void copy_field(json_object *dst, const char *name, json_object *src,
                       const char *key);


int incident_init(const char *dir, int monitor)
{
    g_monitor = monitor;
    snprintf(g_dir, sizeof(g_dir), "%s", dir);
    if (monitor)
        return 0;

    if (make_dirs(g_dir) < 0)
        return -1;
    load_all();
    return 0;
}

int incident_start(int use_llm)
{
    if (!use_llm)
        return 0;
    if (queue_init(&g_queue, sizeof(uint64_t), EG_INCIDENT_QUEUE_SIZE) < 0)
        return -1;
    if (pthread_create(&g_analyzer, NULL, analyzer_main, NULL) != 0) {
        queue_destroy(&g_queue);
        return -1;
    }
    g_analyzing = 1;
    return 0;
}

void incident_cleanup(void)
{
    if (g_analyzing) {
        queue_close(&g_queue);
        pthread_join(g_analyzer, NULL);
        queue_destroy(&g_queue);
        g_analyzing = 0;
    }

    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_n_items; i++)
        json_object_put(g_items[i].obj);
    g_n_items = 0;
    pthread_mutex_unlock(&g_lock);
}

void incident_snapshot(const struct eg_inode_map *map, const pid_t *pids,
                       int n)
{
    eg_conn_table_reset(&g_table);
    parse_tcp_table("/proc/net/tcp", &g_table);
    parse_tcp_table("/proc/net/tcp6", &g_table);

    g_n_snap = n < EG_INCIDENT_MAX_PROCS ? n : EG_INCIDENT_MAX_PROCS;
    for (int i = 0; i < g_n_snap; i++) {
        struct snapshot_proc *sp = &g_snap[i];
        sp->pid = pids[i];
        sp->ok = get_proc_info(pids[i], &sp->info) == 0;
        snapshot_sockets(map, sp);
    }
}

uint64_t incident_create(const struct eg_conn *c, const struct eg_proc_info *pi,
                         const struct eg_judgement *j,
                         const struct eg_incident_response *resp)
{
    pthread_mutex_lock(&g_lock);
    uint64_t id = g_next_id++;
    pthread_mutex_unlock(&g_lock);

    json_object *obj = build_incident(id, c, pi, j, resp,
                                      g_analyzing ? "pending" : "none");
    if (g_monitor) {
        note(EG_LOG_INFO, obj, "report %" PRIu64 " recorded in memory "
             "(monitor mode), %d process(es)", id, resp->victims);
    } else if (save_file(id, obj) < 0) {
        note(EG_LOG_WARN, obj, "report %" PRIu64 " save failed: %s", id,
             strerror(errno));
    } else {
        char path[EG_INCIDENT_PATH_LEN];
        file_path(id, path, sizeof(path));
        note(EG_LOG_INFO, obj, "report %" PRIu64 " saved to %s, "
             "%d process(es)", id, path, resp->victims);
    }

    store(obj);
    notify_send(EG_NOTIFY_INCIDENTS);

    if (g_analyzing && queue_push(&g_queue, &id) < 0) {
        log_warn("incident %" PRIu64 ": analysis queue full, skipped", id);
        set_analysis(id, NULL, "failed");
    }
    return id;
}


json_object *incident_list(void)
{
    json_object *arr = json_object_new_array();
    pthread_mutex_lock(&g_lock);
    for (int i = g_n_items - 1; i >= 0; i--)
        json_object_array_add(arr, summarize(g_items[i].obj));
    pthread_mutex_unlock(&g_lock);
    return arr;
}

json_object *incident_get(uint64_t id)
{
    json_object *copy = NULL;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_n_items; i++) {
        json_object *val;
        if (json_object_object_get_ex(g_items[i].obj, "id", &val) &&
            (uint64_t)json_object_get_int64(val) == id) {
            json_object_deep_copy(g_items[i].obj, &copy, NULL);
            break;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return copy;
}

json_object *incident_changes(uint64_t since, uint64_t *latest)
{
    json_object *arr = json_object_new_array();
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_n_items; i++) {
        if (g_items[i].seq > since)
            json_object_array_add(arr, summarize(g_items[i].obj));
    }
    *latest = g_seq;
    pthread_mutex_unlock(&g_lock);
    return arr;
}


/**
 * 프로세스가 가진 TCP 소켓의 원격 주소 (inode 맵과 TCP 표를 inode로 연결)
 * 같은 소켓을 fd 여러 개로 가져도 한 번만 (맵은 inode 순 정렬)
 */
static void snapshot_sockets(const struct eg_inode_map *map,
                             struct snapshot_proc *sp)
{
    sp->n_sockets = 0;
    unsigned long last = 0;
    for (int i = 0; i < map->n && sp->n_sockets < EG_INCIDENT_MAX_SOCKETS;
         i++) {
        if (map->entries[i].pid != sp->pid || map->entries[i].inode == last)
            continue;
        last = map->entries[i].inode;

        for (int k = 0; k < g_table.n_conns; k++) {
            const struct eg_conn *c = &g_table.conns[k];
            if (c->inode != map->entries[i].inode)
                continue;
            eg_fmt_endpoint(c->family, &c->raddr, c->rport,
                            sp->sockets[sp->n_sockets++], EG_ENDPOINT_LEN);
            break;
        }
    }
}

/**
 * 보고서 JSON
 * id, time, conn_id(소켓 inode),
 * 대표 프로세스 필드(pid, process, user, exe, cmdline, parent, cwd),
 * local, remote, judgement, processes, response, timeline,
 * analysis_state(none|pending|done|failed), analysis
 */
static json_object *build_incident(uint64_t id, const struct eg_conn *c,
                                   const struct eg_proc_info *pi,
                                   const struct eg_judgement *j,
                                   const struct eg_incident_response *resp,
                                   const char *analysis_state)
{
    json_object *obj = json_object_new_object();
    json_object_object_add(obj, "id", json_object_new_int64((int64_t)id));
    json_object_object_add(obj, "time", view_time(time(NULL)));
    json_object_object_add(obj, "conn_id",
                           json_object_new_int64((int64_t)c->inode));

    struct eg_proc_brief brief;
    proc_brief_fill(pi, &brief);
    json_object_object_add(obj, "pid", json_object_new_int(pi->pid));
    json_object_object_add(obj, "process",
                           json_object_new_string(proc_name(pi->exe,
                                                            pi->comm)));
    json_object_object_add(obj, "user", json_object_new_string(pi->user));
    json_object_object_add(obj, "exe", json_object_new_string(pi->exe));
    json_object_object_add(obj, "cmdline",
                           json_object_new_string(brief.cmdline));
    json_object_object_add(obj, "parent", json_object_new_string(brief.parent));
    json_object_object_add(obj, "cwd", json_object_new_string(brief.cwd));

    char local[EG_ENDPOINT_LEN];
    char remote[EG_ENDPOINT_LEN];
    eg_fmt_endpoint(c->family, &c->laddr, c->lport, local, sizeof(local));
    eg_fmt_endpoint(c->family, &c->raddr, c->rport, remote, sizeof(remote));
    json_object_object_add(obj, "local", json_object_new_string(local));
    json_object_object_add(obj, "remote", json_object_new_string(remote));

    json_object *judgement = json_object_new_object();
    view_add_judgement(judgement, j);
    json_object_object_add(obj, "judgement", judgement);

    json_object_object_add(obj, "processes", build_processes(resp));
    json_object_object_add(obj, "response", build_response(c, j, resp));
    json_object_object_add(obj, "timeline", build_timeline(c->inode));
    json_object_object_add(obj, "analysis_state",
                           json_object_new_string(analysis_state));
    json_object_object_add(obj, "analysis", NULL);
    return obj;
}

// 스냅샷의 대상 프로세스 (cmdline은 마스킹, killed는 monitor 모드면 null)
static json_object *build_processes(const struct eg_incident_response *resp)
{
    json_object *arr = json_object_new_array();
    for (int i = 0; i < g_n_snap; i++) {
        const struct snapshot_proc *sp = &g_snap[i];
        const struct eg_proc_info *info = &sp->info;
        json_object *p = json_object_new_object();
        json_object_object_add(p, "pid", json_object_new_int(sp->pid));

        if (sp->ok) {
            char cmdline[EG_CMDLINE_LEN];
            mask_cmdline(info->cmdline, cmdline, sizeof(cmdline));
            json_object_object_add(p, "ppid", json_object_new_int(info->ppid));
            json_object_object_add(p, "process",
                                   json_object_new_string(
                                       proc_name(info->exe, info->comm)));
            json_object_object_add(p, "comm",
                                   json_object_new_string(info->comm));
            json_object_object_add(p, "user",
                                   json_object_new_string(info->user));
            json_object_object_add(p, "exe",
                                   json_object_new_string(info->exe));
            json_object_object_add(p, "exe_deleted",
                                   json_object_new_boolean(info->exe_deleted));
            json_object_object_add(p, "cmdline",
                                   json_object_new_string(cmdline));
            json_object_object_add(p, "cwd",
                                   json_object_new_string(info->cwd));
        }

        json_object *sockets = json_object_new_array();
        for (int k = 0; k < sp->n_sockets; k++)
            json_object_array_add(sockets,
                                  json_object_new_string(sp->sockets[k]));
        json_object_object_add(p, "connections", sockets);

        json_object_object_add(p, "killed", resp->killed == NULL ? NULL :
                               json_object_new_boolean(resp->killed[i]));
        json_object_array_add(arr, p);
    }
    return arr;
}

/**
 * 대응 결과: monitor, victims, killed(수), nft(대상, 성공 여부, 만료 시각),
 * blocklisted (새 LLM BLOCK이면 같은 프로그램의 다른 목적지도 차단)
 */
static json_object *build_response(const struct eg_conn *c,
                                   const struct eg_judgement *j,
                                   const struct eg_incident_response *resp)
{
    json_object *obj = json_object_new_object();
    json_object_object_add(obj, "monitor",
                           json_object_new_boolean(resp->monitor));
    json_object_object_add(obj, "victims", json_object_new_int(resp->victims));

    int killed = 0;
    for (int i = 0; resp->killed != NULL && i < g_n_snap; i++)
        killed += resp->killed[i];
    json_object_object_add(obj, "killed", json_object_new_int(killed));

    json_object *nft = NULL;
    if (!resp->monitor) {
        char remote[EG_ENDPOINT_LEN];
        eg_fmt_endpoint(c->family, &c->raddr, c->rport, remote,
                        sizeof(remote));
        nft = json_object_new_object();
        json_object_object_add(nft, "target", json_object_new_string(remote));
        json_object_object_add(nft, "ok",
                               json_object_new_boolean(resp->nft_ok));
        json_object_object_add(nft, "expires",
                               view_time(time(NULL) + resp->block_timeout));
    }
    json_object_object_add(obj, "nft", nft);
    json_object_object_add(obj, "blocklisted",
                           json_object_new_boolean(
                               strcmp(j->source, "LLM") == 0));
    return obj;
}

// 같은 연결의 이벤트 (PENDING, BLOCK, ACTION 등), 오래된 순
static json_object *build_timeline(unsigned long inode)
{
    int n = event_ring_find_conn(inode, g_timeline, EG_INCIDENT_TIMELINE);
    json_object *arr = json_object_new_array();
    for (int i = 0; i < n; i++)
        json_object_array_add(arr, view_event(&g_timeline[i]));
    return arr;
}

// 분석 스레드: 큐의 보고서마다 LLM 분석 후 결과 반영
static void *analyzer_main(void *arg)
{
    (void)arg;
    uint64_t id;
    while (queue_pop(&g_queue, &id) == 0) {
        json_object *incident = incident_get(id);
        if (incident == NULL)
            continue; // 분석 전에 목록에서 밀려남

        json_object *analysis = NULL;
        char error[256];
        int rc = llm_analyze(incident, &analysis, error, sizeof(error));
        if (rc == EG_LLM_ABORTED) {
            json_object_put(incident);
            break;
        }

        if (rc == 0) {
            note_analysis(incident, analysis);
            set_analysis(id, analysis, "done");
        } else {
            note(EG_LOG_WARN, incident, "report %" PRIu64
                 " analysis failed: %s", id, error);
            set_analysis(id, NULL, "failed");
        }
        json_object_put(incident);
    }
    return NULL;
}

/**
 * 분석 결과와 상태 반영 후 파일 다시 저장, 스트림에 알림
 * analysis 소유권은 보고서로 이동 (보고서가 없으면 해제)
 */
static void set_analysis(uint64_t id, json_object *analysis,
                         const char *state)
{
    json_object *copy = NULL;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_n_items; i++) {
        json_object *val;
        if (!json_object_object_get_ex(g_items[i].obj, "id", &val) ||
            (uint64_t)json_object_get_int64(val) != id)
            continue;

        json_object_object_add(g_items[i].obj, "analysis_state",
                               json_object_new_string(state));
        json_object_object_add(g_items[i].obj, "analysis", analysis);
        analysis = NULL;
        g_items[i].seq = ++g_seq;
        if (!g_monitor)
            json_object_deep_copy(g_items[i].obj, &copy, NULL);
        break;
    }
    pthread_mutex_unlock(&g_lock);
    json_object_put(analysis);

    if (copy != NULL) {
        if (save_file(id, copy) < 0)
            note(EG_LOG_WARN, copy, "report %" PRIu64 " save failed: %s", id,
                 strerror(errno));
        json_object_put(copy);
    }
    notify_send(EG_NOTIFY_INCIDENTS);
}

// 최근 목록에 추가, 가득 차면 가장 오래된 보고서와 파일 삭제
static void store(json_object *obj)
{
    json_object *dropped = NULL;
    uint64_t dropped_id = 0;

    pthread_mutex_lock(&g_lock);
    if (g_n_items == EG_INCIDENT_KEEP) {
        dropped = g_items[0].obj;
        memmove(g_items, g_items + 1, sizeof(g_items[0]) * (g_n_items - 1));
        g_n_items--;
    }
    g_items[g_n_items].obj = obj;
    g_items[g_n_items].seq = ++g_seq;
    g_n_items++;
    pthread_mutex_unlock(&g_lock);

    if (dropped == NULL)
        return;
    json_object *old_id;
    if (json_object_object_get_ex(dropped, "id", &old_id))
        dropped_id = (uint64_t)json_object_get_int64(old_id);
    json_object_put(dropped);

    if (!g_monitor && dropped_id != 0) {
        char path[EG_INCIDENT_PATH_LEN];
        file_path(dropped_id, path, sizeof(path));
        unlink(path);
    }
}

// 임시 파일에 기록, fsync 후 rename
static int save_file(uint64_t id, json_object *obj)
{
    char path[EG_INCIDENT_PATH_LEN];
    char tmp[EG_INCIDENT_PATH_LEN];
    file_path(id, path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s/.incident-%" PRIu64 ".tmp", g_dir, id);

    const char *text = json_object_to_json_string_ext(
        obj, JSON_C_TO_STRING_PRETTY | JSON_C_TO_STRING_NOSLASHESCAPE);

    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0640);
    if (fd < 0)
        return -1;
    if (write_all(fd, text, strlen(text)) < 0 || fsync(fd) < 0) {
        int saved = errno;
        close(fd);
        unlink(tmp);
        errno = saved;
        return -1;
    }
    close(fd);

    if (rename(tmp, path) < 0) {
        int saved = errno;
        unlink(tmp);
        errno = saved;
        return -1;
    }
    return 0;
}

static void file_path(uint64_t id, char *buf, size_t size)
{
    snprintf(buf, size, "%s/incident-%" PRIu64 ".json", g_dir, id);
}

static int write_all(int fd, const char *buf, size_t len)
{
    size_t done = 0;
    while (done < len) {
        ssize_t n = write(fd, buf + done, len - done);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -1;
        done += (size_t)n;
    }
    return 0;
}

// 상위 디렉터리부터 차례로 생성 (이미 있으면 통과), 권한 0750
static int make_dirs(const char *dir)
{
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s", dir);

    for (char *p = path + 1; ; p++) {
        if (*p != '/' && *p != '\0')
            continue;

        char saved = *p;
        *p = '\0';
        if (mkdir(path, 0750) < 0 && errno != EEXIST) {
            log_error("incident_dir %s: %s", path, strerror(errno));
            return -1;
        }
        *p = saved;
        if (saved == '\0')
            return 0;
    }
}

// 최근 EG_INCIDENT_KEEP건을 불러오고 그보다 오래된 파일은 삭제
static void load_all(void)
{
    static uint64_t ids[EG_INCIDENT_SCAN_MAX];
    int n = collect_ids(ids, EG_INCIDENT_SCAN_MAX);
    if (n <= 0)
        return;
    qsort(ids, (size_t)n, sizeof(ids[0]), compare_ids);

    int first = n > EG_INCIDENT_KEEP ? n - EG_INCIDENT_KEEP : 0;
    for (int i = 0; i < first; i++) {
        char path[EG_INCIDENT_PATH_LEN];
        file_path(ids[i], path, sizeof(path));
        unlink(path);
    }

    for (int i = first; i < n; i++) {
        json_object *obj = load_file(ids[i]);
        if (obj == NULL) {
            log_warn("incident %" PRIu64 ": unreadable file skipped", ids[i]);
            continue;
        }
        // 분석 도중 종료된 보고서는 실패로 표시
        json_object *state;
        if (json_object_object_get_ex(obj, "analysis_state", &state) &&
            strcmp(json_object_get_string(state), "pending") == 0)
            json_object_object_add(obj, "analysis_state",
                                   json_object_new_string("failed"));

        g_items[g_n_items].obj = obj;
        g_items[g_n_items].seq = 0;
        g_n_items++;
    }
    g_next_id = ids[n - 1] + 1;
    log_info("loaded %d incident report(s) from %s", g_n_items, g_dir);
}

// incident-<id>.json 파일의 id 수집
static int collect_ids(uint64_t *ids, int max)
{
    DIR *dir = opendir(g_dir);
    if (dir == NULL)
        return -1;

    int n = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && n < max) {
        uint64_t id;
        char rest[8];
        if (sscanf(ent->d_name, "incident-%" SCNu64 "%7s", &id, rest) == 2 &&
            strcmp(rest, ".json") == 0 && id > 0)
            ids[n++] = id;
    }
    closedir(dir);
    return n;
}

static json_object *load_file(uint64_t id)
{
    char path[EG_INCIDENT_PATH_LEN];
    file_path(id, path, sizeof(path));

    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return NULL;

    struct stat st;
    if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) ||
        st.st_size <= 0 || st.st_size > EG_INCIDENT_FILE_MAX) {
        close(fd);
        return NULL;
    }

    char *buf = malloc((size_t)st.st_size + 1);
    if (buf == NULL) {
        close(fd);
        return NULL;
    }
    size_t done = 0;
    while (done < (size_t)st.st_size) {
        ssize_t r = read(fd, buf + done, (size_t)st.st_size - done);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        done += (size_t)r;
    }
    close(fd);
    buf[done] = '\0';

    json_object *obj = json_tokener_parse(buf);
    free(buf);
    if (obj != NULL && !json_object_is_type(obj, json_type_object)) {
        json_object_put(obj);
        return NULL;
    }
    return obj;
}

static int compare_ids(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a;
    uint64_t y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

// 목록용 요약 (잠금 안에서 호출, 값은 복사)
static json_object *summarize(json_object *obj)
{
    json_object *out = json_object_new_object();
    copy_field(out, "id", obj, "id");
    copy_field(out, "time", obj, "time");
    copy_field(out, "conn_id", obj, "conn_id");
    copy_field(out, "pid", obj, "pid");
    copy_field(out, "process", obj, "process");
    copy_field(out, "user", obj, "user");
    copy_field(out, "remote", obj, "remote");
    copy_field(out, "analysis_state", obj, "analysis_state");

    json_object *sub;
    if (json_object_object_get_ex(obj, "judgement", &sub)) {
        copy_field(out, "source", sub, "source");
        copy_field(out, "category", sub, "category");
    }
    if (json_object_object_get_ex(obj, "response", &sub)) {
        copy_field(out, "monitor", sub, "monitor");
        copy_field(out, "victims", sub, "victims");
        copy_field(out, "killed", sub, "killed");
    }
    if (json_object_object_get_ex(obj, "analysis", &sub) && sub != NULL) {
        copy_field(out, "severity", sub, "severity");
        copy_field(out, "attack_type_en", sub, "attack_type_en");
        copy_field(out, "attack_type_ko", sub, "attack_type_ko");
    } else {
        json_object_object_add(out, "severity", NULL);
        json_object_object_add(out, "attack_type_en", NULL);
        json_object_object_add(out, "attack_type_ko", NULL);
    }
    return out;
}

static void copy_field(json_object *dst, const char *name, json_object *src,
                       const char *key)
{
    json_object *val;
    json_object *copy = NULL;
    if (json_object_object_get_ex(src, key, &val) && val != NULL)
        json_object_deep_copy(val, &copy, NULL);
    json_object_object_add(dst, name, copy);
}

// 보고서의 대표 프로세스와 원격 주소로 INCIDENT 줄 출력 (이벤트 링에는 미기록)
static void note(enum eg_log_level level, json_object *obj, const char *fmt,
                 ...)
{
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    json_object *pid = NULL;
    json_object_object_get_ex(obj, "pid", &pid);
    event_note(level, "INCIDENT", get_string(obj, "process"),
               json_object_get_int(pid), get_string(obj, "remote"), "%s", msg);
}

// "report 1 analyzed: high, Reverse shell attempt (T1059.004)"
static void note_analysis(json_object *obj, json_object *analysis)
{
    char mitre[128] = "";
    json_object *list;
    if (json_object_object_get_ex(analysis, "mitre", &list)) {
        size_t used = 0;
        size_t n = json_object_array_length(list);
        for (size_t i = 0; i < n && used < sizeof(mitre); i++)
            used += (size_t)snprintf(mitre + used, sizeof(mitre) - used,
                                     "%s%s", i == 0 ? " (" : ", ",
                                     json_object_get_string(
                                         json_object_array_get_idx(list, i)));
        if (used > 0 && used < sizeof(mitre))
            snprintf(mitre + used, sizeof(mitre) - used, ")");
    }

    json_object *id = NULL;
    json_object_object_get_ex(obj, "id", &id);
    note(EG_LOG_INFO, obj, "report %" PRId64 " analyzed: %s, %s%s",
         json_object_get_int64(id), get_string(analysis, "severity"),
         get_string(analysis, "attack_type_en"), mitre);
}

// 문자열 필드, 없으면 ""
static const char *get_string(json_object *obj, const char *key)
{
    json_object *val;
    if (!json_object_object_get_ex(obj, key, &val) || val == NULL)
        return "";
    return json_object_get_string(val);
}
