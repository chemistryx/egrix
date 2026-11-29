#include "web/view.h"
#include "core/logger.h"
#include "scan/proc_info.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static void add_endpoint_fields(json_object *obj, const struct eg_conn *c);
static void add_proc_fields(json_object *obj,
                            const struct eg_proc_brief *proc);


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
    view_add_judgement(obj, &e->judgement);
    json_object_object_add(obj, "first_seen", view_time(e->first_seen));
    return obj;
}

json_object *view_event(const struct eg_event_record *r)
{
    json_object *obj = json_object_new_object();
    json_object_object_add(obj, "id", json_object_new_int64((int64_t)r->id));
    json_object_object_add(obj, "conn_id",
                           json_object_new_int64((int64_t)r->conn.inode));
    json_object_object_add(obj, "time", view_time_ms(r->time, r->time_ms));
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
    json_object_object_add(obj, "message_ko",
                           json_object_new_string(r->message_ko));

    if (r->has_judgement)
        view_add_judgement(obj, &r->judgement);
    return obj;
}


void view_add_judgement(json_object *obj, const struct eg_judgement *j)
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
    json_object_object_add(obj, "reason_ko",
                           json_object_new_string(j->reason_ko));
}

// ISO 8601 로컬 시각과 UTC 오프셋 "2026-11-24T21:30:00+09:00"
json_object *view_time(time_t t)
{
    return view_time_ms(t, -1);
}

// ms가 0 이상이면 초 뒤에 ".123" 추가
json_object *view_time_ms(time_t t, int ms)
{
    struct tm tm;
    char date[24];
    char zone[8];
    localtime_r(&t, &tm);
    strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%S", &tm);
    size_t n = strftime(zone, sizeof(zone), "%z", &tm);

    // %z는 "+0900" 형식이므로 끝 두 자리 앞에 ':' 삽입
    char offset[12] = "";
    if (n == 5)
        snprintf(offset, sizeof(offset), "%.3s:%s", zone, zone + 3);

    char buf[64];
    if (ms >= 0)
        snprintf(buf, sizeof(buf), "%s.%03d%s", date, ms, offset);
    else
        snprintf(buf, sizeof(buf), "%s%s", date, offset);
    return json_object_new_string(buf);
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


static void add_proc_fields(json_object *obj,
                            const struct eg_proc_brief *proc)
{
    json_object_object_add(obj, "cmdline",
                           json_object_new_string(proc->cmdline));
    json_object_object_add(obj, "parent", json_object_new_string(proc->parent));
    json_object_object_add(obj, "cwd", json_object_new_string(proc->cwd));
}

