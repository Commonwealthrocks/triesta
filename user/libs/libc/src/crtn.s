// crtn.s
// last updated: 17/11/2026
.section .init
    popq %rbp
    ret
.section .fini
    popq %rbp
    ret
.section .note.GNU-stack,"",@progbits

// end