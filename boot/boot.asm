;; boot.asm
;; last updated: 25/11/2026
[org 0x7c00]
[bits 16]
start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    mov [boot_drive], dl
    mov ah, 0x42
    mov si, dap_stage2
    mov dl, [boot_drive]
    int 0x13
    jc .boot_err
    mov dl, [boot_drive]
    jmp 0x0000:0x7E00
.boot_err:
    cli
    hlt
    jmp .boot_err

boot_drive db 0
dap_stage2:
    db 0x10, 0
    dw 3
    dw 0x7E00, 0x0000
    dq 1
times 510-($-$$) db 0
dw 0xAA55
[bits 16]
stage2:
    jmp short stage2_main
    nop
    nop
kernel_sectors: dd 1024
boot_drive_s2:  db 0
stage2_main:
    mov [boot_drive_s2], dl
    in al, 0x92
    test al, 2
    jnz .a20_ready
    or al, 2
    and al, 0xFE
    out 0x92, al
.a20_ready:
    mov di, 0x0504
    xor ebx, ebx
    xor ebp, ebp
.e820_loop:
    mov eax, 0xE820
    mov ecx, 24
    mov edx, 0x534D4150
    int 0x15
    jc .e820_done
    cmp eax, 0x534D4150
    jne .e820_done
    inc ebp
    test ebx, ebx
    je .e820_done
    cmp ebp, 40
    jae .e820_done
    add di, 24
    jmp .e820_loop
.e820_done:
    mov dword [0x0500], ebp
    mov eax, [kernel_sectors]
    mov [sectors_rem], eax
.load_kernel_loop:
    mov eax, [sectors_rem]
    test eax, eax
    jz .load_kernel_done
    cmp eax, 64
    jbe .chunk_ok
    mov eax, 64
.chunk_ok:
    mov [dap_k_count], ax
    mov ah, 0x42
    mov si, dap_kernel
    mov dl, [boot_drive_s2]
    int 0x13
    jc hang
    cli
    push ds
    push es
    lgdt [gdt32_descriptor]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp $+2
    mov bx, DATA32_SEG
    mov ds, bx
    mov es, bx
    and al, 0xFE
    mov cr0, eax
    jmp $+2
    xor bx, bx
    mov ds, bx
    mov es, bx
    mov esi, 0x10000
    mov edi, [dest_phys]
    movzx ecx, word [dap_k_count]
    shl ecx, 7
    cld
    a32 rep movsd
    pop es
    pop ds
    sti
    movzx eax, word [dap_k_count]
    add dword [dap_k_lba], eax
    adc dword [dap_k_lba + 4], 0
    sub dword [sectors_rem], eax
    shl eax, 9
    add dword [dest_phys], eax
    jmp .load_kernel_loop
.load_kernel_done:
    mov ax, 0x4F01
    mov cx, 0x17D
    mov di, 0x1000          
    int 0x10
    cmp ax, 0x004F
    jne .try_1024
    cmp word [0x1012], 1920
    jne .try_1024
    mov bx, 0x417D
    jmp .set_vbe_mode
.try_1024:
    mov ax, 0x4F01
    mov cx, 0x144
    mov di, 0x1000          
    int 0x10
    mov bx, 0x4144
.set_vbe_mode:
    mov eax, dword [0x1028]
    mov dword [0x0900], eax 
    mov ax, word [0x1010]
    mov word [0x0904], ax   
    mov al, byte [0x1019]
    mov byte [0x0906], al   
    mov ax, word [0x1012]
    mov word [0x0908], ax
    mov ax, word [0x1014]
    mov word [0x090A], ax
    mov dword [0x090C], 0
    mov dword [0x0910], 0
    mov dword [0x0914], 0
    mov dword [0x0918], 0
    mov dword [0x091C], 0
    mov ax, 0x4F02
    int 0x10
    cli                     
    lgdt [gdt32_descriptor] 
    mov eax, cr0
    or eax, 1               
    mov cr0, eax
    jmp CODE32_SEG:init_pm32 
;; transition to 32-bit protected mode since tthat step is needed to
;; get into 64-bit mode
[bits 32]
init_pm32:
    mov ax, DATA32_SEG
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov esp, 0x800000
    mov edi, 0x1000
    mov cr3, edi            
    xor eax, eax
    mov ecx, 6144           
    rep stosd               
    mov edi, 0x1000
    mov dword [edi], 0x2007
    mov dword [edi + 0x1000], 0x3003
    mov dword [edi + 0x1008], 0x4003
    mov dword [edi + 0x1010], 0x5003
    mov dword [edi + 0x1018], 0x6003
    mov edi, 0x3000
    mov eax, 0x83
    mov ecx, 2048
.map_pages:
    mov [edi], eax
    add eax, 0x200000       
    add edi, 8              
    loop .map_pages
    mov eax, cr4
    or eax, 1 << 5
    or eax, 1 << 9
    or eax, 1 << 10
    mov cr4, eax
    mov ecx, 0xC0000080
    rdmsr
    or eax, (1 << 8) | (1 << 11)
    wrmsr
    mov eax, cr0
    or eax, 1 << 31
    mov cr0, eax
    lgdt [gdt64_descriptor]
    jmp CODE64_SEG:init_lm64
[bits 64]
init_lm64:
    mov ax, 0
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov rsp, 0x800000
    mov rax, 0x100000
    call rax
hang:
    hlt
    jmp hang
align 4
dap_kernel:
    db 0x10, 0
dap_k_count:
    dw 64
    dw 0x0000, 0x1000
dap_k_lba:
    dq 4
dest_phys:
    dd 0x100000
sectors_rem:
    dd 0
gdt_start:
    dq 0x0                  
gdt32_code:                 
    dq 0x00cf9a000000ffff   
gdt32_data:                 
    dq 0x00cf92000000ffff   
gdt64_code:
    dq 0x0020980000000000   
gdt_end:
gdt32_descriptor:
    dw gdt_end - gdt_start - 1
    dd gdt_start
gdt64_descriptor:
    dw gdt_end - gdt_start - 1
    dq gdt_start            
CODE32_SEG equ gdt32_code - gdt_start
DATA32_SEG equ gdt32_data - gdt_start
CODE64_SEG equ gdt64_code - gdt_start
times 2048-($-$$) db 0

;; end