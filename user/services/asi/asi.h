// asi.h
// last updated: 26/12/2026
#pragma once
#include <triesta/fs.h>
#include <triesta/handle.h>
#include <triesta/io.h>
#include <triesta/path.h>
#include <triesta/proc.h>
#include <triesta/raw.h>
#include <triesta/sys.h>
#include <triesta/wait.h>
extern void *memcpy(void *dst, const void *src, usize n);
extern void *memset(void *dst, int c, usize n);
extern void *memmove(void *dst, const void *src, usize n);
extern usize strlen(const char *s);
extern int strcmp(const char *a, const char *b);
extern int strncmp(const char *a, const char *b, usize n);
extern char *strcpy(char *dst, const char *src);
extern char *strncpy(char *dst, const char *src, usize n);
extern char *strchr(const char *s, int c);
extern void *malloc(usize size);
extern void free(void *ptr);
#define ASI_MAX_SERVICES 128
#define ASI_MAX_CFG_BYTES 131072U
#define ASI_USERS_MAX_BYTES 65536U
#define ASI_CFG_REL "System/Configuration/asi.ini"
#define ASI_CFG_TMP_TEL "System/Configuration/asi.ini.tmp"
#define ASI_USERS_REL "System/Configuration/users.ini"
#define ASI_RUNTIME_DIR_REL "System/Runtime"
#define ASI_STATUS_REL "System/Runtime/services.status"
#define ASI_STATUS_TMP_REL "System/Runtime/services.status.tmp"
#define ASI_IPC_CTRL_REL "System/IPC/asi.ctrl"
#define ASI_IPC_REPLY_PREFIX "System/IPC/asi.reply"
#define ASI_DEFAULT_STOP_MS 3000U
#define ASI_CRASH_WINDOW_NS 15000000000ULL
#define ASI_CRASH_MAX_RAPID 5U
enum svc_state_enum
{
    _svc_stopped = 0,
    _svc_running,
    _svc_stopping,
    _svc_restarting,
    _svc_failed,
    _svc_disabled
};
struct service
{
    char name_[32];
    char desc_[128];
    char cmd_[1024];
    char type_[16];
    char user_[32];
    char after_[32];
    u32 uid_;
    u32 gid_;
    bool has_gid_;
    u32 stop_timeout_ms_;
    bool is_enabled_;
    bool should_restart_;
    bool seen_in_cfg_;
    bool restart_after_stop_;
    bool remove_after_stop_;
    enum svc_state_enum state_;
    tin_handle proc_h_;
    i32 pid_;
    int restart_cnt_;
    u32 rapid_crashes_;
    u64 window_start_ns_;
    u64 next_restart_ns_;
    u64 stop_deadline_ns_;
    char status_[16];
};
struct asi_cfg_entry
{
    char name_[32];
    char desc_[128];
    char cmd_[1024];
    char type_[16];
    char user_[32];
    char after_[32];
    u32 gid_;
    bool has_gid_;
    u32 stop_timeout_ms_;
    bool is_enabled_;
    bool should_restart_;
    bool has_type_;
    bool has_enabled_;
};
struct asi_cfg_plan
{
    bool quiet_boot_;
    int count_;
    struct asi_cfg_entry svcs_[ASI_MAX_SERVICES];
};
extern struct service asi_svcs__[ASI_MAX_SERVICES];
extern int asi_num_svcs__;
extern bool asi_quiet_boot__;
extern bool asi_shutting_down__;
extern bool asi_shutdown_reboot__;
extern u64 asi_shutdown_deadline_ns__;
extern const tin_startinfo *asi_si__;
extern tin_handle asi_root_h__;
void asi__print(const char *s);
void asi__fmt_u32(char **p, char *end, u32 v);
void asi__fmt_i32(char **p, char *end, i32 v);
void asi__fmt_str(char **p, char *end, const char *s);
void asi__print_svc(const char *prefix, const char *name, i32 pid);
void asi__trim_ws(char *s);
void asi__strip_comment(char *s);
bool asi__is_case_eq(const char *a, const char *b);
bool asi__parse_bool(const char *s, bool *out_b);
bool asi__parse_u32(const char *s, u32 *out_v);
bool asi__has_rel_file(const char *rel);
int asi__read_rel_file(const char *rel, char *buf, usize cap, usize *out_len);
int asi__write_rel_file(const char *rel, const char *data, usize len, u32 mode);
int asi__write_rel_atomic(const char *tmp_rel, const char *dst_rel, const char *data, usize len, u32 mode);
bool asi__split_cmd_exe(const char *cmd, char *out_exe, usize exe_cap);
bool asi__read_and_validate(struct asi_cfg_plan *out_plan, char *err_buf, usize err_cap);
void asi__seed_fallback_plan(struct asi_cfg_plan *plan);
bool asi__set_ini_key(const char *section, const char *key, const char *val);
bool asi__lookup_user_cred(const char *users_text, const char *user, u32 *out_uid, u32 *out_gid, char *out_dir, usize dir_cap);
void asi__set_svc_state(struct service *s, enum svc_state_enum st);
tin_handle asi__spawn_service(const struct service *s, const char *cmd_override, i32 *out_pid);
void asi__request_stop_service(struct service *s, u64 now_ns, bool restart_after, bool remove_after);
bool asi__escalate_stop_if_due(struct service *s, u64 now_ns);
void asi__finish_stop_service(struct service *s, u64 now_ns);
struct service *asi__find_service(const char *name);
struct service *asi__get_or_add_service(const char *name);
void asi__remove_service_at(int idx);
void asi__write_status(void);
bool asi__load_config(bool is_initial, char *out_err, usize err_cap);
void asi__init_ctrl(void);
void asi__poll_ctrl(u64 now_ns);
void asi__complete_power_transition(bool is_reboot);

// end