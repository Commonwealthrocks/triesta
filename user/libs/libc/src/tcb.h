// tcb.h
// last updated: 27/12/2026
#pragma once
#include <netdb.h>
#include <triesta_types.h>
#define TRIESTA_MAX_PTHREAD_KEYS 256
struct __pthread_cleanup_node;
struct __triesta_tcb
{
    int tid_;
    int errno_val_;
    int detached_;
    int join_futex_;
    void *(*start_fn_)(void *);
    void *start_arg_;
    void *retval_;
    void *stack_map_base_;
    usize stack_map_len_;
    struct __triesta_tcb *reap_next_;
    struct __pthread_cleanup_node *cleanup_head_;
    int cancel_state_;
    int cancel_type_;
    int cancel_pending_;
    void *tls_keys_[TRIESTA_MAX_PTHREAD_KEYS];
    u32 tls_key_gen_[TRIESTA_MAX_PTHREAD_KEYS];
    void **tls_dtv_;
    void **tls_dtv_raw_;
    u32 *tls_dtv_gen_;
    u32 tls_dtv_cap_;
    void **tls_retired_;
    u32 tls_retired_cnt_;
    u32 tls_retired_cap_;
    char dlerror_buf_[128];
    bool has_dlerror_;
    struct hostent dns_hostent_;
    char *dns_addr_list_[2];
    u32 dns_ipv4_addr_;
    char dns_name_[256];
    char inet_ntoa_buf_[16];
};
struct __triesta_tcb *__libc_cur_tcb(void);
void __libc_init_main_tcb(const void *phdrs, u16 phnum);
void __libc_set_tls_box(u64 *box, struct __triesta_tcb *tcb);
usize __libc_pt_tls_info(u64 *out_img_addr, usize *out_filesz, usize *out_memsz, usize *out_align);
void __libc_free_tls_dtv(struct __triesta_tcb *tcb);

// end