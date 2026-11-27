#include "web/view.h"
#include "core/logger.h"
#include "scan/proc_info.h"

#include <string.h>
#include <time.h>

static void add_endpoint_fields(json_object *obj, const struct eg_conn *c);
static void add_judgement_fields(json_object *obj,
                                 const struct eg_judgement *j);
static void add_proc_fields(json_object *obj,
                            const struct eg_proc_brief *proc);
static json_object *iso_time(time_t t);


json_object *view_conn(const struct eg_conn_entry *e)
{
    json_object *obj = json_object_new_object();
    json_object_object_add(obj, "id",
                           json_object_new_int64((int64_t)e->conn.inode));
    json_object_object_add(obj, "pid", json_object_new_int(e->pid));
    json_object_object_add(obj, "process",
                           json_object_new_string(proc_name(e->exe, e->comm)));
    json_object_object_add(obj, "comm", json_object_new_string(e->comm));
    json_object_object_add(obj, "user", json_object_new_string(e->user));
    json_object_object_add(obj, "exe", json_object_new_string(e->exe));
    add_proc_fields(obj, &e->proc);
    add_endpoint_fields(obj, &e->conn);
    add_judgement_fields(obj, &e->judgement);
    json_object_object_add(obj, "first_seen", iso_time(e->first_seen));
    return obj;
}

json_object *view_event(const struct eg_event_record *r)
{
    json_object *obj = json_object_new_object();
    json_object_object_add(obj, "id", json_object_new_int64((int64_t)r->id));
    json_object_object_add(obj, "conn_id",
                           json_object_new_int64((int64_t)r->conn.inode));
    json_object_object_add(obj, "time", iso_time(r->time));
    json_object_object_add(obj, "level",
                           json_object_new_string(log_level_name(r->level)));
    json_object_object_add(obj, "tag", json_object_new_string(r->tag));
    json_object_object_add(obj, "pid", json_object_new_int(r->pid));
    json_object_object_add(obj, "process",
                           json_object_new_string(proc_name(r->exe, r->comm)));
    json_object_object_add(obj, "comm", json_object_new_string(r->comm));
    json_object_object_add(obj, "user", json_object_new_string(r->user));
    json_object_object_add(obj, "exe", json_object_new_string(r->exe));
    add_proc_fields(obj, &r->proc);
    add_endpoint_fields(obj, &r->conn);
    json_object_object_add(obj, "message", json_object_new_string(r->message));

    if (r->has_judgement)
        add_judgement_fields(obj, &r->judgement);
    return obj;
}


// "local", "remote" 필드 추가 ("1.2.3.4:80" 형식)
static void add_endpoint_fields(json_object *obj, const struct eg_conn *c)
{
    char local[INET6_ADDRSTRLEN + 8];
    char remote[INET6_ADDRSTRLEN + 8];
    eg_fmt_endpoint(c->family, &c->laddr, c->lport, local, sizeof(local));
    eg_fmt_endpoint(c->family, &c->raddr, c->rport, remote, sizeof(remote));
    json_object_object_add(obj, "local", json_object_new_string(local));
    json_object_object_add(obj, "remote", json_object_new_string(remote));
}

static void add_judgement_fields(json_object *obj,
                                 const struct eg_judgement *j)
{
    json_object_object_add(obj, "verdict",
                           json_object_new_string(eg_verdict_str(j->verdict)));
    json_object_object_add(obj, "source", json_object_new_string(j->source));
    json_object_object_add(obj, "confidence",
                           json_object_new_double(j->confidence));
    json_object_object_add(obj, "category",
                           json_object_new_string(j->category));
    json_object *signals = json_object_new_array();
    for (int i = 0; i < j->signal_count; i++)
        json_object_array_add(signals, json_object_new_string(j->signals[i]));
    json_object_object_add(obj, "signals", signals);
    json_object_object_add(obj, "reason", json_object_new_string(j->reason));
}

static void add_proc_fields(json_object *obj,
                            const struct eg_proc_brief *proc)
{
    json_object_object_add(obj, "cmdline",
                           json_object_new_string(proc->cmdline));
    json_object_object_add(obj, "parent", json_object_new_string(proc->parent));
    json_object_object_add(obj, "cwd", json_object_new_string(proc->cwd));
}

// ISO 8601 로컬 시각과 UTC 오프셋 "2026-11-24T21:30:00+09:00"
static json_object *iso_time(time_t t)
{
    struct tm tm;
    char buf[32];
    localtime_r(&t, &tm);
    size_t n = strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S%z", &tm);

    // %z는 "+0900" 형식이므로 끝 두 자리 앞에 ':' 삽입
    if (n >= 2 && n + 1 < sizeof(buf)) {
        memmove(buf + n - 1, buf + n - 2, 3);
        buf[n - 2] = ':';
    }
    return json_object_new_string(buf);
}
