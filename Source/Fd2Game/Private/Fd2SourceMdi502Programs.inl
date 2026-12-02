// Generated from original SBPRO2.MDI 2aa48568783f6c41df8dfb7e699181299e306fa330415a178fc48b23036c9a77
// Full direct-call/branch closure of real-mode502 entry3ED8; no instruction substitution.
enum class Op { Adc,Add,And,Call,Cmp,Cbw,Dec,Div,Imul,In,Inc,Ja,Jae,Jb,Jbe,Jcxz,Je,Jg,Jge,Jl,Jmp,Jne,Js,Lds,Loop,Mov,Mul,Not,Or,Out,Pop,Push,Rcl,Ret,Sar,Sbb,Shl,Shr,Sub,Test,Xlatb };
static constexpr Instruction Program[]={
{0x2aa4,0x2aa5,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x2aa5,0x2aa7,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x2aa7,0x2aaa,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::BP,R::None,4}}, // mov bl, byte ptr [bp + 4]
{0x2aaa,0x2aac,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x2aac,0x2ab0,Op::Mov,{K::Reg,1,R::AH},{K::Mem,1,R::None,R::BX,R::None,3199}}, // mov ah, byte ptr [bx + 0xc7f]
{0x2ab0,0x2ab4,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::BX,R::None,3163}}, // mov bl, byte ptr [bx + 0xc5b]
{0x2ab4,0x2ab7,Op::Add,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::BP,R::None,6}}, // add bl, byte ptr [bp + 6]
{0x2ab7,0x2ab9,Op::Mov,{K::Reg,1,R::BH},{K::Reg,1,R::AH}}, // mov bh, ah
{0x2ab9,0x2abc,Op::Mov,{K::Reg,1,R::CL},{K::Mem,1,R::None,R::BP,R::None,8}}, // mov cl, byte ptr [bp + 8]
{0x2abc,0x2abe,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,10966},{}}, // jmp 0x2ad6
{0x2abe,0x2abf,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x2abf,0x2ac1,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x2ac1,0x2ac4,Op::Mov,{K::Reg,2,R::BX},{K::Mem,2,R::None,R::BP,R::None,4}}, // mov bx, word ptr [bp + 4]
{0x2ac4,0x2ac8,Op::Mov,{K::Reg,1,R::AH},{K::Mem,1,R::None,R::BX,R::None,3253}}, // mov ah, byte ptr [bx + 0xcb5]
{0x2ac8,0x2acc,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::BX,R::None,3235}}, // mov bl, byte ptr [bx + 0xca3]
{0x2acc,0x2acf,Op::Add,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::BP,R::None,6}}, // add bl, byte ptr [bp + 6]
{0x2acf,0x2ad1,Op::Mov,{K::Reg,1,R::BH},{K::Reg,1,R::AH}}, // mov bh, ah
{0x2ad1,0x2ad4,Op::Mov,{K::Reg,1,R::CL},{K::Mem,1,R::None,R::BP,R::None,8}}, // mov cl, byte ptr [bp + 8]
{0x2ad4,0x2ad6,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,10966},{}}, // jmp 0x2ad6
{0x2ad6,0x2ad7,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x2ad7,0x2adb,Op::Mov,{K::Reg,2,R::DX},{K::Mem,2,R::None,R::None,R::None,3381}}, // mov dx, word ptr [0xd35]
{0x2adb,0x2add,Op::Add,{K::Reg,1,R::DL},{K::Reg,1,R::BH}}, // add dl, bh
{0x2add,0x2ae0,Op::Adc,{K::Reg,1,R::DH},{K::Imm,1,R::None,R::None,R::None,0}}, // adc dh, 0
{0x2ae0,0x2ae2,Op::Add,{K::Reg,1,R::DL},{K::Reg,1,R::BH}}, // add dl, bh
{0x2ae2,0x2ae5,Op::Adc,{K::Reg,1,R::DH},{K::Imm,1,R::None,R::None,R::None,0}}, // adc dh, 0
{0x2ae5,0x2ae7,Op::Mov,{K::Reg,1,R::AL},{K::Reg,1,R::BL}}, // mov al, bl
{0x2ae7,0x2ae8,Op::Out,{K::Reg,2,R::DX},{K::Reg,1,R::AL}}, // out dx, al
{0x2ae8,0x2aea,Op::Mov,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,6}}, // mov ah, 6
{0x2aea,0x2aeb,Op::In,{K::Reg,1,R::AL},{K::Reg,2,R::DX}}, // in al, dx
{0x2aeb,0x2aed,Op::Dec,{K::Reg,1,R::AH},{}}, // dec ah
{0x2aed,0x2aef,Op::Jne,{K::Imm,2,R::None,R::None,R::None,10986},{}}, // jne 0x2aea
{0x2aef,0x2af1,Op::Mov,{K::Reg,1,R::AL},{K::Reg,1,R::CL}}, // mov al, cl
{0x2af1,0x2af2,Op::Inc,{K::Reg,2,R::DX},{}}, // inc dx
{0x2af2,0x2af3,Op::Out,{K::Reg,2,R::DX},{K::Reg,1,R::AL}}, // out dx, al
{0x2af3,0x2af4,Op::Dec,{K::Reg,2,R::DX},{}}, // dec dx
{0x2af4,0x2af6,Op::Mov,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,8}}, // mov ah, 8
{0x2af6,0x2af7,Op::In,{K::Reg,1,R::AL},{K::Reg,2,R::DX}}, // in al, dx
{0x2af7,0x2af9,Op::Dec,{K::Reg,1,R::AH},{}}, // dec ah
{0x2af9,0x2afb,Op::Jne,{K::Imm,2,R::None,R::None,R::None,10998},{}}, // jne 0x2af6
{0x2afb,0x2afc,Op::Ret,{},{}}, // ret 
{0x2ca6,0x2ca7,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x2ca7,0x2ca9,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x2ca9,0x2caa,Op::Push,{K::Reg,2,R::DS},{}}, // push ds
{0x2caa,0x2cab,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x2cab,0x2cac,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x2cac,0x2caf,Op::Mov,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,0}}, // mov si, 0
{0x2caf,0x2cb2,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BP,R::None,4}}, // mov ax, word ptr [bp + 4]
{0x2cb2,0x2cb7,Op::Test,{K::Mem,1,R::None,R::SI,R::None,4923},{K::Imm,1,R::None,R::None,R::None,128}}, // test byte ptr [si + 0x133b], 0x80
{0x2cb7,0x2cb9,Op::Je,{K::Imm,2,R::None,R::None,R::None,11461},{}}, // je 0x2cc5
{0x2cb9,0x2cbd,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,4539},{K::Reg,1,R::AH}}, // cmp byte ptr [si + 0x11bb], ah
{0x2cbd,0x2cbf,Op::Jne,{K::Imm,2,R::None,R::None,R::None,11461},{}}, // jne 0x2cc5
{0x2cbf,0x2cc3,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,4731},{K::Reg,1,R::AL}}, // cmp byte ptr [si + 0x127b], al
{0x2cc3,0x2cc5,Op::Je,{K::Imm,2,R::None,R::None,R::None,11471},{}}, // je 0x2ccf
{0x2cc5,0x2cc6,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x2cc6,0x2cca,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,192}}, // cmp si, 0xc0
{0x2cca,0x2ccc,Op::Jb,{K::Imm,2,R::None,R::None,R::None,11442},{}}, // jb 0x2cb2
{0x2ccc,0x2ccf,Op::Mov,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,65535}}, // mov si, 0xffff
{0x2ccf,0x2cd1,Op::Mov,{K::Reg,2,R::AX},{K::Reg,2,R::SI}}, // mov ax, si
{0x2cd1,0x2cd2,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x2cd2,0x2cd3,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x2cd3,0x2cd4,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x2cd4,0x2cd5,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x2cd5,0x2cd6,Op::Ret,{},{}}, // ret 
{0x3085,0x3086,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3086,0x3088,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3088,0x3089,Op::Push,{K::Reg,2,R::DS},{}}, // push ds
{0x3089,0x308a,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x308a,0x308b,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x308b,0x308e,Op::Mov,{K::Reg,2,R::SI},{K::Mem,2,R::None,R::BP,R::None,4}}, // mov si, word ptr [bp + 4]
{0x308e,0x3093,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5273},{K::Imm,1,R::None,R::None,R::None,3}}, // cmp byte ptr [si + 0x1499], 3
{0x3093,0x3095,Op::Je,{K::Imm,2,R::None,R::None,R::None,12513},{}}, // je 0x30e1
{0x3095,0x3098,Op::Mov,{K::Reg,2,R::DX},{K::Imm,2,R::None,R::None,R::None,65535}}, // mov dx, 0xffff
{0x3098,0x309c,Op::Mov,{K::Reg,2,R::BX},{K::Mem,2,R::None,R::None,R::None,5128}}, // mov bx, word ptr [0x1408]
{0x309c,0x309d,Op::Inc,{K::Reg,2,R::DX},{}}, // inc dx
{0x309d,0x30a0,Op::Cmp,{K::Reg,2,R::DX},{K::Imm,2,R::None,R::None,R::None,18}}, // cmp dx, 0x12
{0x30a0,0x30a2,Op::Je,{K::Imm,2,R::None,R::None,R::None,12505},{}}, // je 0x30d9
{0x30a2,0x30a3,Op::Inc,{K::Reg,2,R::BX},{}}, // inc bx
{0x30a3,0x30a6,Op::Cmp,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,18}}, // cmp bx, 0x12
{0x30a6,0x30a8,Op::Jne,{K::Imm,2,R::None,R::None,R::None,12459},{}}, // jne 0x30ab
{0x30a8,0x30ab,Op::Mov,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,0}}, // mov bx, 0
{0x30ab,0x30af,Op::Mov,{K::Mem,2,R::None,R::None,R::None,5128},{K::Reg,2,R::BX}}, // mov word ptr [0x1408], bx
{0x30af,0x30b4,Op::Cmp,{K::Mem,1,R::None,R::BX,R::None,6729},{K::Imm,1,R::None,R::None,R::None,255}}, // cmp byte ptr [bx + 0x1a49], 0xff
{0x30b4,0x30b6,Op::Jne,{K::Imm,2,R::None,R::None,R::None,12444},{}}, // jne 0x309c
{0x30b6,0x30ba,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5293},{K::Reg,1,R::BL}}, // mov byte ptr [si + 0x14ad], bl
{0x30ba,0x30bc,Op::Mov,{K::Reg,2,R::DI},{K::Reg,2,R::BX}}, // mov di, bx
{0x30bc,0x30c0,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,5313}}, // mov bl, byte ptr [si + 0x14c1]
{0x30c0,0x30c4,Op::Inc,{K::Mem,1,R::None,R::BX,R::None,6713},{}}, // inc byte ptr [bx + 0x1a39]
{0x30c4,0x30c8,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6729},{K::Reg,1,R::BL}}, // mov byte ptr [di + 0x1a49], bl
{0x30c8,0x30cd,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,249}}, // mov byte ptr [si + 0x1539], 0xf9
{0x30cd,0x30ce,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x30ce,0x30d1,Op::Call,{K::Imm,2,R::None,R::None,R::None,12676},{}}, // call 0x3184
{0x30d1,0x30d4,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x30d4,0x30d5,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x30d5,0x30d6,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x30d6,0x30d7,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x30d7,0x30d8,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x30d8,0x30d9,Op::Ret,{},{}}, // ret 
{0x30d9,0x30dc,Op::Call,{K::Imm,2,R::None,R::None,R::None,14070},{}}, // call 0x36f6
{0x30dc,0x30dd,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x30dd,0x30de,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x30de,0x30df,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x30df,0x30e0,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x30e0,0x30e1,Op::Ret,{},{}}, // ret 
{0x30e1,0x30e4,Op::Mov,{K::Reg,2,R::DX},{K::Imm,2,R::None,R::None,R::None,65535}}, // mov dx, 0xffff
{0x30e4,0x30e8,Op::Mov,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::None,R::None,5130}}, // mov di, word ptr [0x140a]
{0x30e8,0x30ea,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x30ea,0x30eb,Op::Inc,{K::Reg,2,R::DX},{}}, // inc dx
{0x30eb,0x30ee,Op::Cmp,{K::Reg,2,R::DX},{K::Imm,2,R::None,R::None,R::None,6}}, // cmp dx, 6
{0x30ee,0x30f0,Op::Je,{K::Imm,2,R::None,R::None,R::None,12505},{}}, // je 0x30d9
{0x30f0,0x30f1,Op::Inc,{K::Reg,2,R::DI},{}}, // inc di
{0x30f1,0x30f4,Op::Cmp,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,6}}, // cmp di, 6
{0x30f4,0x30f6,Op::Jne,{K::Imm,2,R::None,R::None,R::None,12537},{}}, // jne 0x30f9
{0x30f6,0x30f9,Op::Mov,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,0}}, // mov di, 0
{0x30f9,0x30fd,Op::Mov,{K::Mem,2,R::None,R::None,R::None,5130},{K::Reg,2,R::DI}}, // mov word ptr [0x140a], di
{0x30fd,0x3101,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::DI,R::None,3361}}, // mov bl, byte ptr [di + 0xd21]
{0x3101,0x3106,Op::Cmp,{K::Mem,1,R::None,R::BX,R::None,6729},{K::Imm,1,R::None,R::None,R::None,255}}, // cmp byte ptr [bx + 0x1a49], 0xff
{0x3106,0x3108,Op::Jne,{K::Imm,2,R::None,R::None,R::None,12522},{}}, // jne 0x30ea
{0x3108,0x310d,Op::Cmp,{K::Mem,1,R::None,R::BX,R::None,6732},{K::Imm,1,R::None,R::None,R::None,255}}, // cmp byte ptr [bx + 0x1a4c], 0xff
{0x310d,0x310f,Op::Jne,{K::Imm,2,R::None,R::None,R::None,12522},{}}, // jne 0x30ea
{0x310f,0x3113,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5293},{K::Reg,1,R::BL}}, // mov byte ptr [si + 0x14ad], bl
{0x3113,0x3115,Op::Mov,{K::Reg,2,R::DI},{K::Reg,2,R::BX}}, // mov di, bx
{0x3115,0x3119,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,5313}}, // mov bl, byte ptr [si + 0x14c1]
{0x3119,0x311d,Op::Inc,{K::Mem,1,R::None,R::BX,R::None,6713},{}}, // inc byte ptr [bx + 0x1a39]
{0x311d,0x3121,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6729},{K::Reg,1,R::BL}}, // mov byte ptr [di + 0x1a49], bl
{0x3121,0x3125,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6732},{K::Reg,1,R::BL}}, // mov byte ptr [di + 0x1a4c], bl
{0x3125,0x3127,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,12488},{}}, // jmp 0x30c8
{0x3127,0x3128,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3128,0x312a,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x312a,0x312b,Op::Push,{K::Reg,2,R::DS},{}}, // push ds
{0x312b,0x312c,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x312c,0x312d,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x312d,0x3130,Op::Mov,{K::Reg,2,R::SI},{K::Mem,2,R::None,R::BP,R::None,4}}, // mov si, word ptr [bp + 4]
{0x3130,0x3135,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5293},{K::Imm,1,R::None,R::None,R::None,255}}, // cmp byte ptr [si + 0x14ad], 0xff
{0x3135,0x3137,Op::Je,{K::Imm,2,R::None,R::None,R::None,12671},{}}, // je 0x317f
{0x3137,0x313c,Op::And,{K::Mem,1,R::None,R::SI,R::None,5473},{K::Imm,1,R::None,R::None,R::None,223}}, // and byte ptr [si + 0x1561], 0xdf
{0x313c,0x3141,Op::Or,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,1}}, // or byte ptr [si + 0x1539], 1
{0x3141,0x3142,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3142,0x3145,Op::Call,{K::Imm,2,R::None,R::None,R::None,12676},{}}, // call 0x3184
{0x3145,0x3148,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x3148,0x314a,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x314a,0x314e,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,5313}}, // mov bl, byte ptr [si + 0x14c1]
{0x314e,0x3152,Op::Dec,{K::Mem,1,R::None,R::BX,R::None,6713},{}}, // dec byte ptr [bx + 0x1a39]
{0x3152,0x3156,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,5293}}, // mov bl, byte ptr [si + 0x14ad]
{0x3156,0x315b,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5273},{K::Imm,1,R::None,R::None,R::None,3}}, // cmp byte ptr [si + 0x1499], 3
{0x315b,0x315d,Op::Jne,{K::Imm,2,R::None,R::None,R::None,12642},{}}, // jne 0x3162
{0x315d,0x3162,Op::Mov,{K::Mem,1,R::None,R::BX,R::None,6732},{K::Imm,1,R::None,R::None,R::None,255}}, // mov byte ptr [bx + 0x1a4c], 0xff
{0x3162,0x3167,Op::Mov,{K::Mem,1,R::None,R::BX,R::None,6729},{K::Imm,1,R::None,R::None,R::None,255}}, // mov byte ptr [bx + 0x1a49], 0xff
{0x3167,0x316c,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5293},{K::Imm,1,R::None,R::None,R::None,255}}, // mov byte ptr [si + 0x14ad], 0xff
{0x316c,0x3171,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5273},{K::Imm,1,R::None,R::None,R::None,3}}, // cmp byte ptr [si + 0x1499], 3
{0x3171,0x3173,Op::Je,{K::Imm,2,R::None,R::None,R::None,12666},{}}, // je 0x317a
{0x3173,0x3178,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5273},{K::Imm,1,R::None,R::None,R::None,0}}, // cmp byte ptr [si + 0x1499], 0
{0x3178,0x317a,Op::Jne,{K::Imm,2,R::None,R::None,R::None,12671},{}}, // jne 0x317f
{0x317a,0x317f,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5253},{K::Imm,1,R::None,R::None,R::None,0}}, // mov byte ptr [si + 0x1485], 0
{0x317f,0x3180,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x3180,0x3181,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x3181,0x3182,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x3182,0x3183,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3183,0x3184,Op::Ret,{},{}}, // ret 
{0x3184,0x3185,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3185,0x3187,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3187,0x318a,Op::Sub,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,50}}, // sub sp, 0x32
{0x318a,0x318b,Op::Push,{K::Reg,2,R::DS},{}}, // push ds
{0x318b,0x318c,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x318c,0x318d,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x318d,0x3190,Op::Mov,{K::Reg,2,R::SI},{K::Mem,2,R::None,R::BP,R::None,4}}, // mov si, word ptr [bp + 4]
{0x3190,0x3195,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5293},{K::Imm,1,R::None,R::None,R::None,255}}, // cmp byte ptr [si + 0x14ad], 0xff
{0x3195,0x3197,Op::Jne,{K::Imm,2,R::None,R::None,R::None,12698},{}}, // jne 0x319a
{0x3197,0x319a,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13298},{}}, // jmp 0x33f2
{0x319a,0x319f,Op::Test,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,64}}, // test byte ptr [si + 0x1539], 0x40
{0x319f,0x31a1,Op::Je,{K::Imm,2,R::None,R::None,R::None,12743},{}}, // je 0x31c7
{0x31a1,0x31a5,Op::Mov,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::SI,R::None,5313}}, // mov di, word ptr [si + 0x14c1]
{0x31a5,0x31a8,Op::And,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,15}}, // and di, 0xf
{0x31a8,0x31ac,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,6409}}, // mov al, byte ptr [di + 0x1909]
{0x31ac,0x31b0,Op::Mul,{K::Mem,1,R::None,R::DI,R::None,6473},{}}, // mul byte ptr [di + 0x1949]
{0x31b0,0x31b2,Op::Shl,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl ax, 1
{0x31b2,0x31b4,Op::Mov,{K::Reg,1,R::AL},{K::Reg,1,R::AH}}, // mov al, ah
{0x31b4,0x31b6,Op::Cmp,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,1}}, // cmp al, 1
{0x31b6,0x31b8,Op::Sbb,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,255}}, // sbb al, 0xff
{0x31b8,0x31bc,Op::Mul,{K::Mem,1,R::None,R::SI,R::None,5393},{}}, // mul byte ptr [si + 0x1511]
{0x31bc,0x31be,Op::Shl,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl ax, 1
{0x31be,0x31c0,Op::Mov,{K::Reg,1,R::AL},{K::Reg,1,R::AH}}, // mov al, ah
{0x31c0,0x31c2,Op::Cmp,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,1}}, // cmp al, 1
{0x31c2,0x31c4,Op::Sbb,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,255}}, // sbb al, 0xff
{0x31c4,0x31c7,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-8},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 8], al
{0x31c7,0x31ca,Op::Mov,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,0}}, // mov ax, 0
{0x31ca,0x31cf,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5273},{K::Imm,1,R::None,R::None,R::None,3}}, // cmp byte ptr [si + 0x1499], 3
{0x31cf,0x31d1,Op::Jne,{K::Imm,2,R::None,R::None,R::None,12756},{}}, // jne 0x31d4
{0x31d1,0x31d4,Op::Mov,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // mov ax, 1
{0x31d4,0x31d7,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-16},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0x10], ax
{0x31d7,0x31db,Op::Mov,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::SI,R::None,5293}}, // mov di, word ptr [si + 0x14ad]
{0x31db,0x31df,Op::And,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,255}}, // and di, 0xff
{0x31df,0x31e3,Op::Mov,{K::Reg,1,R::CL},{K::Mem,1,R::None,R::None,R::None,5132}}, // mov cl, byte ptr [0x140c]
{0x31e3,0x31e7,Op::Mov,{K::Reg,1,R::DL},{K::Mem,1,R::None,R::DI,R::None,3343}}, // mov dl, byte ptr [di + 0xd0f]
{0x31e7,0x31e9,Op::Or,{K::Reg,2,R::AX},{K::Reg,2,R::AX}}, // or ax, ax
{0x31e9,0x31eb,Op::Je,{K::Imm,2,R::None,R::None,R::None,12802},{}}, // je 0x3202
{0x31eb,0x31ed,Op::Or,{K::Reg,1,R::CL},{K::Reg,1,R::DL}}, // or cl, dl
{0x31ed,0x31f1,Op::Cmp,{K::Reg,1,R::CL},{K::Mem,1,R::None,R::None,R::None,5132}}, // cmp cl, byte ptr [0x140c]
{0x31f1,0x31f3,Op::Jne,{K::Imm,2,R::None,R::None,R::None,12790},{}}, // jne 0x31f6
{0x31f3,0x31f6,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,12917},{}}, // jmp 0x3275
{0x31f6,0x31fa,Op::Mov,{K::Mem,1,R::None,R::None,R::None,5132},{K::Reg,1,R::CL}}, // mov byte ptr [0x140c], cl
{0x31fa,0x31fd,Op::Mov,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,260}}, // mov bx, 0x104
{0x31fd,0x3200,Op::Call,{K::Imm,2,R::None,R::None,R::None,10967},{}}, // call 0x2ad7
{0x3200,0x3202,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,12917},{}}, // jmp 0x3275
{0x3202,0x3204,Op::Not,{K::Reg,1,R::DL},{}}, // not dl
{0x3204,0x3206,Op::And,{K::Reg,1,R::CL},{K::Reg,1,R::DL}}, // and cl, dl
{0x3206,0x320a,Op::Cmp,{K::Reg,1,R::CL},{K::Mem,1,R::None,R::None,R::None,5132}}, // cmp cl, byte ptr [0x140c]
{0x320a,0x320c,Op::Je,{K::Imm,2,R::None,R::None,R::None,12917},{}}, // je 0x3275
{0x320c,0x3210,Op::Mov,{K::Mem,1,R::None,R::None,R::None,5132},{K::Reg,1,R::CL}}, // mov byte ptr [0x140c], cl
{0x3210,0x3213,Op::Mov,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,260}}, // mov bx, 0x104
{0x3213,0x3216,Op::Call,{K::Imm,2,R::None,R::None,R::None,10967},{}}, // call 0x2ad7
{0x3216,0x321a,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,3307}}, // mov al, byte ptr [di + 0xceb]
{0x321a,0x321b,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x321b,0x321c,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x321c,0x321e,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x321e,0x3223,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,15}}, // mov word ptr [bp + 2], 0xf
{0x3223,0x3224,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3224,0x3225,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3225,0x3226,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3226,0x3228,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3228,0x322d,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,128}}, // mov word ptr [bp + 2], 0x80
{0x322d,0x322e,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x322e,0x322f,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x322f,0x3232,Op::Call,{K::Imm,2,R::None,R::None,R::None,10916},{}}, // call 0x2aa4
{0x3232,0x3235,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x3235,0x3239,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,3325}}, // mov al, byte ptr [di + 0xcfd]
{0x3239,0x323a,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x323a,0x323b,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x323b,0x323d,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x323d,0x3242,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,15}}, // mov word ptr [bp + 2], 0xf
{0x3242,0x3243,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3243,0x3244,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3244,0x3245,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3245,0x3247,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3247,0x324c,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,128}}, // mov word ptr [bp + 2], 0x80
{0x324c,0x324d,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x324d,0x324e,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x324e,0x3251,Op::Call,{K::Imm,2,R::None,R::None,R::None,10916},{}}, // call 0x2aa4
{0x3251,0x3254,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x3254,0x3258,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,3289}}, // mov al, byte ptr [di + 0xcd9]
{0x3258,0x325a,Op::Mov,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov ah, 0
{0x325a,0x325b,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x325b,0x325c,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x325c,0x325e,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x325e,0x3263,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,0}}, // mov word ptr [bp + 2], 0
{0x3263,0x3264,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3264,0x3265,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3265,0x3266,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3266,0x3268,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3268,0x326d,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,176}}, // mov word ptr [bp + 2], 0xb0
{0x326d,0x326e,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x326e,0x326f,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x326f,0x3272,Op::Call,{K::Imm,2,R::None,R::None,R::None,10942},{}}, // call 0x2abe
{0x3272,0x3275,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x3275,0x3279,Op::Cmp,{K::Mem,2,R::None,R::BP,R::None,-16},{K::Imm,2,R::None,R::None,R::None,0}}, // cmp word ptr [bp - 0x10], 0
{0x3279,0x327b,Op::Jne,{K::Imm,2,R::None,R::None,R::None,12926},{}}, // jne 0x327e
{0x327b,0x327e,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13156},{}}, // jmp 0x3364
{0x327e,0x3280,Op::Mov,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov ah, 0
{0x3280,0x3282,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x3282,0x3286,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,5293}}, // mov bl, byte ptr [si + 0x14ad]
{0x3286,0x3289,Op::Add,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,3}}, // add bx, 3
{0x3289,0x328c,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-2},{K::Reg,2,R::BX}}, // mov word ptr [bp - 2], bx
{0x328c,0x3290,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BX,R::None,3127}}, // mov al, byte ptr [bx + 0xc37]
{0x3290,0x3293,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-4},{K::Reg,2,R::AX}}, // mov word ptr [bp - 4], ax
{0x3293,0x3297,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BX,R::None,3145}}, // mov al, byte ptr [bx + 0xc49]
{0x3297,0x329a,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-6},{K::Reg,2,R::AX}}, // mov word ptr [bp - 6], ax
{0x329a,0x329c,Op::Mov,{K::Reg,2,R::BX},{K::Reg,2,R::SI}}, // mov bx, si
{0x329c,0x32a0,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,6253}}, // mov ax, word ptr [bx + si + 0x186d]
{0x32a0,0x32a3,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-22},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0x16], ax
{0x32a3,0x32a7,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,6213}}, // mov ax, word ptr [bx + si + 0x1845]
{0x32a7,0x32aa,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-24},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0x18], ax
{0x32aa,0x32ae,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,6053}}, // mov al, byte ptr [si + 0x17a5]
{0x32ae,0x32b1,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-26},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x1a], al
{0x32b1,0x32b5,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,6073}}, // mov al, byte ptr [si + 0x17b9]
{0x32b5,0x32b8,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-28},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x1c], al
{0x32b8,0x32bc,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,6333}}, // mov ax, word ptr [bx + si + 0x18bd]
{0x32bc,0x32bf,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-30},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0x1e], ax
{0x32bf,0x32c3,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,6293}}, // mov ax, word ptr [bx + si + 0x1895]
{0x32c3,0x32c6,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-32},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0x20], ax
{0x32c6,0x32ca,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,6013}}, // mov al, byte ptr [si + 0x177d]
{0x32ca,0x32cd,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-34},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x22], al
{0x32cd,0x32d1,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,6033}}, // mov al, byte ptr [si + 0x1791]
{0x32d1,0x32d4,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-36},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x24], al
{0x32d4,0x32d8,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,6093}}, // mov al, byte ptr [si + 0x17cd]
{0x32d8,0x32db,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-38},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x26], al
{0x32db,0x32df,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,6113}}, // mov al, byte ptr [si + 0x17e1]
{0x32df,0x32e2,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-40},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x28], al
{0x32e2,0x32e6,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,6133}}, // mov al, byte ptr [si + 0x17f5]
{0x32e6,0x32e9,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-42},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x2a], al
{0x32e9,0x32ed,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,6153}}, // mov al, byte ptr [si + 0x1809]
{0x32ed,0x32f0,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-44},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x2c], al
{0x32f0,0x32f5,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-48},{K::Imm,2,R::None,R::None,R::None,0}}, // mov word ptr [bp - 0x30], 0
{0x32f5,0x32f9,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,6173}}, // mov ax, word ptr [bx + si + 0x181d]
{0x32f9,0x32fc,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-46},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0x2e], ax
{0x32fc,0x3300,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5493}}, // mov al, byte ptr [si + 0x1575]
{0x3300,0x3302,Op::Shr,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,1}}, // shr al, 1
{0x3302,0x3305,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-50},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x32], al
{0x3305,0x3309,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,6373}}, // mov al, byte ptr [si + 0x18e5]
{0x3309,0x330c,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-20},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x14], al
{0x330c,0x3310,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5433}}, // mov al, byte ptr [si + 0x1539]
{0x3310,0x3313,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-18},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x12], al
{0x3313,0x3318,Op::Test,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,128}}, // test byte ptr [si + 0x1539], 0x80
{0x3318,0x331a,Op::Je,{K::Imm,2,R::None,R::None,R::None,13085},{}}, // je 0x331d
{0x331a,0x331d,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13305},{}}, // jmp 0x33f9
{0x331d,0x3322,Op::Test,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,64}}, // test byte ptr [si + 0x1539], 0x40
{0x3322,0x3324,Op::Je,{K::Imm,2,R::None,R::None,R::None,13095},{}}, // je 0x3327
{0x3324,0x3327,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13307},{}}, // jmp 0x33fb
{0x3327,0x332c,Op::Test,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,32}}, // test byte ptr [si + 0x1539], 0x20
{0x332c,0x332e,Op::Je,{K::Imm,2,R::None,R::None,R::None,13105},{}}, // je 0x3331
{0x332e,0x3331,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13309},{}}, // jmp 0x33fd
{0x3331,0x3336,Op::Test,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,16}}, // test byte ptr [si + 0x1539], 0x10
{0x3336,0x3338,Op::Je,{K::Imm,2,R::None,R::None,R::None,13115},{}}, // je 0x333b
{0x3338,0x333b,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13312},{}}, // jmp 0x3400
{0x333b,0x3340,Op::Test,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,8}}, // test byte ptr [si + 0x1539], 8
{0x3340,0x3342,Op::Je,{K::Imm,2,R::None,R::None,R::None,13125},{}}, // je 0x3345
{0x3342,0x3345,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13315},{}}, // jmp 0x3403
{0x3345,0x334a,Op::Test,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,1}}, // test byte ptr [si + 0x1539], 1
{0x334a,0x334c,Op::Je,{K::Imm,2,R::None,R::None,R::None,13135},{}}, // je 0x334f
{0x334c,0x334f,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13318},{}}, // jmp 0x3406
{0x334f,0x3353,Op::Cmp,{K::Mem,2,R::None,R::BP,R::None,-16},{K::Imm,2,R::None,R::None,R::None,0}}, // cmp word ptr [bp - 0x10], 0
{0x3353,0x3355,Op::Jne,{K::Imm,2,R::None,R::None,R::None,13144},{}}, // jne 0x3358
{0x3355,0x3358,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13298},{}}, // jmp 0x33f2
{0x3358,0x335d,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-16},{K::Imm,2,R::None,R::None,R::None,0}}, // mov word ptr [bp - 0x10], 0
{0x335d,0x3360,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,-18}}, // mov al, byte ptr [bp - 0x12]
{0x3360,0x3364,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x1539], al
{0x3364,0x3366,Op::Mov,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov ah, 0
{0x3366,0x3368,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x3368,0x336c,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,5293}}, // mov bl, byte ptr [si + 0x14ad]
{0x336c,0x336f,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-2},{K::Reg,2,R::BX}}, // mov word ptr [bp - 2], bx
{0x336f,0x3373,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BX,R::None,3127}}, // mov al, byte ptr [bx + 0xc37]
{0x3373,0x3376,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-4},{K::Reg,2,R::AX}}, // mov word ptr [bp - 4], ax
{0x3376,0x337a,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BX,R::None,3145}}, // mov al, byte ptr [bx + 0xc49]
{0x337a,0x337d,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-6},{K::Reg,2,R::AX}}, // mov word ptr [bp - 6], ax
{0x337d,0x337f,Op::Mov,{K::Reg,2,R::BX},{K::Reg,2,R::SI}}, // mov bx, si
{0x337f,0x3383,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,5773}}, // mov ax, word ptr [bx + si + 0x168d]
{0x3383,0x3386,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-22},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0x16], ax
{0x3386,0x338a,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,5733}}, // mov ax, word ptr [bx + si + 0x1665]
{0x338a,0x338d,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-24},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0x18], ax
{0x338d,0x3391,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5553}}, // mov al, byte ptr [si + 0x15b1]
{0x3391,0x3394,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-26},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x1a], al
{0x3394,0x3398,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5573}}, // mov al, byte ptr [si + 0x15c5]
{0x3398,0x339b,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-28},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x1c], al
{0x339b,0x339f,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,5933}}, // mov ax, word ptr [bx + si + 0x172d]
{0x339f,0x33a2,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-30},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0x1e], ax
{0x33a2,0x33a6,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,5893}}, // mov ax, word ptr [bx + si + 0x1705]
{0x33a6,0x33a9,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-32},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0x20], ax
{0x33a9,0x33ad,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5513}}, // mov al, byte ptr [si + 0x1589]
{0x33ad,0x33b0,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-34},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x22], al
{0x33b0,0x33b4,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5533}}, // mov al, byte ptr [si + 0x159d]
{0x33b4,0x33b7,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-36},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x24], al
{0x33b7,0x33bb,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5593}}, // mov al, byte ptr [si + 0x15d9]
{0x33bb,0x33be,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-38},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x26], al
{0x33be,0x33c2,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5613}}, // mov al, byte ptr [si + 0x15ed]
{0x33c2,0x33c5,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-40},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x28], al
{0x33c5,0x33c9,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5633}}, // mov al, byte ptr [si + 0x1601]
{0x33c9,0x33cc,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-42},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x2a], al
{0x33cc,0x33d0,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5653}}, // mov al, byte ptr [si + 0x1615]
{0x33d0,0x33d3,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-44},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x2c], al
{0x33d3,0x33d7,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,5813}}, // mov ax, word ptr [bx + si + 0x16b5]
{0x33d7,0x33da,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-48},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0x30], ax
{0x33da,0x33de,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,5693}}, // mov ax, word ptr [bx + si + 0x163d]
{0x33de,0x33e1,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-46},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0x2e], ax
{0x33e1,0x33e5,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5493}}, // mov al, byte ptr [si + 0x1575]
{0x33e5,0x33e8,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-50},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x32], al
{0x33e8,0x33ec,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5673}}, // mov al, byte ptr [si + 0x1629]
{0x33ec,0x33ef,Op::Mov,{K::Mem,1,R::None,R::BP,R::None,-20},{K::Reg,1,R::AL}}, // mov byte ptr [bp - 0x14], al
{0x33ef,0x33f2,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13075},{}}, // jmp 0x3313
{0x33f2,0x33f3,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x33f3,0x33f4,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x33f4,0x33f5,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x33f5,0x33f7,Op::Mov,{K::Reg,2,R::SP},{K::Reg,2,R::BP}}, // mov sp, bp
{0x33f7,0x33f8,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x33f8,0x33f9,Op::Ret,{},{}}, // ret 
{0x33f9,0x33fb,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13321},{}}, // jmp 0x3409
{0x33fb,0x33fd,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13418},{}}, // jmp 0x346a
{0x33fd,0x3400,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13534},{}}, // jmp 0x34de
{0x3400,0x3403,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13634},{}}, // jmp 0x3542
{0x3403,0x3406,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13688},{}}, // jmp 0x3578
{0x3406,0x3409,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13762},{}}, // jmp 0x35c2
{0x3409,0x340d,Op::Mov,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::SI,R::None,5313}}, // mov di, word ptr [si + 0x14c1]
{0x340d,0x3410,Op::And,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,15}}, // and di, 0xf
{0x3410,0x3414,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,6489}}, // mov al, byte ptr [di + 0x1959]
{0x3414,0x3417,Op::Mov,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,64}}, // mov di, 0x40
{0x3417,0x3419,Op::Cmp,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,64}}, // cmp al, 0x40
{0x3419,0x341b,Op::Jge,{K::Imm,2,R::None,R::None,R::None,13342},{}}, // jge 0x341e
{0x341b,0x341e,Op::Mov,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,0}}, // mov di, 0
{0x341e,0x3421,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BP,R::None,-22}}, // mov ax, word ptr [bp - 0x16]
{0x3421,0x3423,Op::Mov,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,4}}, // mov cl, 4
{0x3423,0x3425,Op::Shr,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // shr ax, cl
{0x3425,0x3427,Op::Mov,{K::Reg,1,R::AL},{K::Reg,1,R::AH}}, // mov al, ah
{0x3427,0x3429,Op::Or,{K::Reg,2,R::AX},{K::Reg,2,R::DI}}, // or ax, di
{0x3429,0x342c,Op::Or,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,-26}}, // or al, byte ptr [bp - 0x1a]
{0x342c,0x342d,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x342d,0x342e,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x342e,0x342f,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x342f,0x3431,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3431,0x3436,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,32}}, // mov word ptr [bp + 2], 0x20
{0x3436,0x3437,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3437,0x343a,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-4},{}}, // push word ptr [bp - 4]
{0x343a,0x343d,Op::Call,{K::Imm,2,R::None,R::None,R::None,10916},{}}, // call 0x2aa4
{0x343d,0x3440,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x3440,0x3443,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BP,R::None,-24}}, // mov ax, word ptr [bp - 0x18]
{0x3443,0x3445,Op::Mov,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,4}}, // mov cl, 4
{0x3445,0x3447,Op::Shr,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // shr ax, cl
{0x3447,0x3449,Op::Mov,{K::Reg,1,R::AL},{K::Reg,1,R::AH}}, // mov al, ah
{0x3449,0x344b,Op::Or,{K::Reg,2,R::AX},{K::Reg,2,R::DI}}, // or ax, di
{0x344b,0x344e,Op::Or,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,-28}}, // or al, byte ptr [bp - 0x1c]
{0x344e,0x344f,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x344f,0x3450,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3450,0x3451,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3451,0x3453,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3453,0x3458,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,32}}, // mov word ptr [bp + 2], 0x20
{0x3458,0x3459,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3459,0x345c,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-6},{}}, // push word ptr [bp - 6]
{0x345c,0x345f,Op::Call,{K::Imm,2,R::None,R::None,R::None,10916},{}}, // call 0x2aa4
{0x345f,0x3462,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x3462,0x3467,Op::And,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,127}}, // and byte ptr [si + 0x1539], 0x7f
{0x3467,0x346a,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13085},{}}, // jmp 0x331d
{0x346a,0x346d,Op::Mov,{K::Reg,2,R::BX},{K::Mem,2,R::None,R::BP,R::None,-30}}, // mov bx, word ptr [bp - 0x1e]
{0x346d,0x346f,Op::Shr,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,1}}, // shr bx, 1
{0x346f,0x3471,Op::Shr,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,1}}, // shr bx, 1
{0x3471,0x3473,Op::Mov,{K::Reg,1,R::BL},{K::Reg,1,R::BH}}, // mov bl, bh
{0x3473,0x3477,Op::Test,{K::Mem,1,R::None,R::BP,R::None,-20},{K::Imm,1,R::None,R::None,R::None,1}}, // test byte ptr [bp - 0x14], 1
{0x3477,0x3479,Op::Je,{K::Imm,2,R::None,R::None,R::None,13444},{}}, // je 0x3484
{0x3479,0x347b,Op::Mov,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,127}}, // mov cl, 0x7f
{0x347b,0x347d,Op::Mov,{K::Reg,1,R::AL},{K::Reg,1,R::BH}}, // mov al, bh
{0x347d,0x3480,Op::Mul,{K::Mem,1,R::None,R::BP,R::None,-8},{}}, // mul byte ptr [bp - 8]
{0x3480,0x3482,Op::Div,{K::Reg,1,R::CL},{}}, // div cl
{0x3482,0x3484,Op::Mov,{K::Reg,1,R::BL},{K::Reg,1,R::AL}}, // mov bl, al
{0x3484,0x3486,Op::Not,{K::Reg,1,R::BL},{}}, // not bl
{0x3486,0x3489,Op::And,{K::Reg,1,R::BL},{K::Imm,1,R::None,R::None,R::None,63}}, // and bl, 0x3f
{0x3489,0x348c,Op::Or,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::BP,R::None,-34}}, // or bl, byte ptr [bp - 0x22]
{0x348c,0x348d,Op::Push,{K::Reg,2,R::BX},{}}, // push bx
{0x348d,0x348e,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x348e,0x348f,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x348f,0x3491,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3491,0x3496,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,64}}, // mov word ptr [bp + 2], 0x40
{0x3496,0x3497,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3497,0x349a,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-4},{}}, // push word ptr [bp - 4]
{0x349a,0x349d,Op::Call,{K::Imm,2,R::None,R::None,R::None,10916},{}}, // call 0x2aa4
{0x349d,0x34a0,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x34a0,0x34a3,Op::Mov,{K::Reg,2,R::BX},{K::Mem,2,R::None,R::BP,R::None,-32}}, // mov bx, word ptr [bp - 0x20]
{0x34a3,0x34a5,Op::Shr,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,1}}, // shr bx, 1
{0x34a5,0x34a7,Op::Shr,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,1}}, // shr bx, 1
{0x34a7,0x34a9,Op::Mov,{K::Reg,1,R::BL},{K::Reg,1,R::BH}}, // mov bl, bh
{0x34a9,0x34ad,Op::Test,{K::Mem,1,R::None,R::BP,R::None,-20},{K::Imm,1,R::None,R::None,R::None,2}}, // test byte ptr [bp - 0x14], 2
{0x34ad,0x34af,Op::Je,{K::Imm,2,R::None,R::None,R::None,13498},{}}, // je 0x34ba
{0x34af,0x34b1,Op::Mov,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,127}}, // mov cl, 0x7f
{0x34b1,0x34b3,Op::Mov,{K::Reg,1,R::AL},{K::Reg,1,R::BH}}, // mov al, bh
{0x34b3,0x34b6,Op::Mul,{K::Mem,1,R::None,R::BP,R::None,-8},{}}, // mul byte ptr [bp - 8]
{0x34b6,0x34b8,Op::Div,{K::Reg,1,R::CL},{}}, // div cl
{0x34b8,0x34ba,Op::Mov,{K::Reg,1,R::BL},{K::Reg,1,R::AL}}, // mov bl, al
{0x34ba,0x34bc,Op::Not,{K::Reg,1,R::BL},{}}, // not bl
{0x34bc,0x34bf,Op::And,{K::Reg,1,R::BL},{K::Imm,1,R::None,R::None,R::None,63}}, // and bl, 0x3f
{0x34bf,0x34c2,Op::Or,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::BP,R::None,-36}}, // or bl, byte ptr [bp - 0x24]
{0x34c2,0x34c3,Op::Push,{K::Reg,2,R::BX},{}}, // push bx
{0x34c3,0x34c4,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x34c4,0x34c5,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x34c5,0x34c7,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x34c7,0x34cc,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,64}}, // mov word ptr [bp + 2], 0x40
{0x34cc,0x34cd,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x34cd,0x34d0,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-6},{}}, // push word ptr [bp - 6]
{0x34d0,0x34d3,Op::Call,{K::Imm,2,R::None,R::None,R::None,10916},{}}, // call 0x2aa4
{0x34d3,0x34d6,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x34d6,0x34db,Op::And,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,191}}, // and byte ptr [si + 0x1539], 0xbf
{0x34db,0x34de,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13095},{}}, // jmp 0x3327
{0x34de,0x34e1,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,-38}}, // mov al, byte ptr [bp - 0x26]
{0x34e1,0x34e2,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x34e2,0x34e3,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x34e3,0x34e4,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x34e4,0x34e6,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x34e6,0x34eb,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,96}}, // mov word ptr [bp + 2], 0x60
{0x34eb,0x34ec,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x34ec,0x34ef,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-4},{}}, // push word ptr [bp - 4]
{0x34ef,0x34f2,Op::Call,{K::Imm,2,R::None,R::None,R::None,10916},{}}, // call 0x2aa4
{0x34f2,0x34f5,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x34f5,0x34f8,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,-40}}, // mov al, byte ptr [bp - 0x28]
{0x34f8,0x34f9,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x34f9,0x34fa,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x34fa,0x34fb,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x34fb,0x34fd,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x34fd,0x3502,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,96}}, // mov word ptr [bp + 2], 0x60
{0x3502,0x3503,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3503,0x3506,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-6},{}}, // push word ptr [bp - 6]
{0x3506,0x3509,Op::Call,{K::Imm,2,R::None,R::None,R::None,10916},{}}, // call 0x2aa4
{0x3509,0x350c,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x350c,0x350f,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,-42}}, // mov al, byte ptr [bp - 0x2a]
{0x350f,0x3510,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3510,0x3511,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3511,0x3512,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3512,0x3514,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3514,0x3519,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,128}}, // mov word ptr [bp + 2], 0x80
{0x3519,0x351a,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x351a,0x351d,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-4},{}}, // push word ptr [bp - 4]
{0x351d,0x3520,Op::Call,{K::Imm,2,R::None,R::None,R::None,10916},{}}, // call 0x2aa4
{0x3520,0x3523,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x3523,0x3526,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,-44}}, // mov al, byte ptr [bp - 0x2c]
{0x3526,0x3527,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3527,0x3528,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3528,0x3529,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3529,0x352b,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x352b,0x3530,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,128}}, // mov word ptr [bp + 2], 0x80
{0x3530,0x3531,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3531,0x3534,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-6},{}}, // push word ptr [bp - 6]
{0x3534,0x3537,Op::Call,{K::Imm,2,R::None,R::None,R::None,10916},{}}, // call 0x2aa4
{0x3537,0x353a,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x353a,0x353f,Op::And,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,223}}, // and byte ptr [si + 0x1539], 0xdf
{0x353f,0x3542,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13105},{}}, // jmp 0x3331
{0x3542,0x3545,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,-46}}, // mov al, byte ptr [bp - 0x2e]
{0x3545,0x3546,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3546,0x3547,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3547,0x3548,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3548,0x354a,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x354a,0x354f,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,224}}, // mov word ptr [bp + 2], 0xe0
{0x354f,0x3550,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3550,0x3553,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-6},{}}, // push word ptr [bp - 6]
{0x3553,0x3556,Op::Call,{K::Imm,2,R::None,R::None,R::None,10916},{}}, // call 0x2aa4
{0x3556,0x3559,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x3559,0x355c,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,-45}}, // mov al, byte ptr [bp - 0x2d]
{0x355c,0x355d,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x355d,0x355e,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x355e,0x355f,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x355f,0x3561,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3561,0x3566,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,224}}, // mov word ptr [bp + 2], 0xe0
{0x3566,0x3567,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3567,0x356a,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-4},{}}, // push word ptr [bp - 4]
{0x356a,0x356d,Op::Call,{K::Imm,2,R::None,R::None,R::None,10916},{}}, // call 0x2aa4
{0x356d,0x3570,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x3570,0x3575,Op::And,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,239}}, // and byte ptr [si + 0x1539], 0xef
{0x3575,0x3578,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13115},{}}, // jmp 0x333b
{0x3578,0x357b,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BP,R::None,-48}}, // mov ax, word ptr [bp - 0x30]
{0x357b,0x357d,Op::Mov,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,4}}, // mov cl, 4
{0x357d,0x357f,Op::Shr,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // shr ax, cl
{0x357f,0x3582,Op::And,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,14}}, // and ah, 0xe
{0x3582,0x3585,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,-50}}, // mov al, byte ptr [bp - 0x32]
{0x3585,0x3587,Op::And,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,1}}, // and al, 1
{0x3587,0x3589,Op::Or,{K::Reg,1,R::AL},{K::Reg,1,R::AH}}, // or al, ah
{0x3589,0x358b,Op::Or,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,48}}, // or al, 0x30
{0x358b,0x358f,Op::Mov,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::SI,R::None,5313}}, // mov di, word ptr [si + 0x14c1]
{0x358f,0x3592,Op::And,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,15}}, // and di, 0xf
{0x3592,0x3596,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::DI,R::None,6425}}, // mov bl, byte ptr [di + 0x1919]
{0x3596,0x3599,Op::Cmp,{K::Reg,1,R::BL},{K::Imm,1,R::None,R::None,R::None,27}}, // cmp bl, 0x1b
{0x3599,0x359b,Op::Jbe,{K::Imm,2,R::None,R::None,R::None,13732},{}}, // jbe 0x35a4
{0x359b,0x359e,Op::Cmp,{K::Reg,1,R::BL},{K::Imm,1,R::None,R::None,R::None,100}}, // cmp bl, 0x64
{0x359e,0x35a0,Op::Jb,{K::Imm,2,R::None,R::None,R::None,13734},{}}, // jb 0x35a6
{0x35a0,0x35a2,Op::And,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,223}}, // and al, 0xdf
{0x35a2,0x35a4,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13734},{}}, // jmp 0x35a6
{0x35a4,0x35a6,Op::And,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,239}}, // and al, 0xef
{0x35a6,0x35a7,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x35a7,0x35a8,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x35a8,0x35a9,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x35a9,0x35ab,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x35ab,0x35b0,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,192}}, // mov word ptr [bp + 2], 0xc0
{0x35b0,0x35b1,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x35b1,0x35b4,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-2},{}}, // push word ptr [bp - 2]
{0x35b4,0x35b7,Op::Call,{K::Imm,2,R::None,R::None,R::None,10942},{}}, // call 0x2abe
{0x35b7,0x35ba,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x35ba,0x35bf,Op::And,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,247}}, // and byte ptr [si + 0x1539], 0xf7
{0x35bf,0x35c2,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13125},{}}, // jmp 0x3345
{0x35c2,0x35c6,Op::Cmp,{K::Mem,2,R::None,R::BP,R::None,-16},{K::Imm,2,R::None,R::None,R::None,1}}, // cmp word ptr [bp - 0x10], 1
{0x35c6,0x35c8,Op::Jne,{K::Imm,2,R::None,R::None,R::None,13771},{}}, // jne 0x35cb
{0x35c8,0x35cb,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,14062},{}}, // jmp 0x36ee
{0x35cb,0x35cf,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5273}}, // mov al, byte ptr [si + 0x1499]
{0x35cf,0x35d1,Op::Cmp,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,2}}, // cmp al, 2
{0x35d1,0x35d3,Op::Jne,{K::Imm,2,R::None,R::None,R::None,13782},{}}, // jne 0x35d6
{0x35d3,0x35d6,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13995},{}}, // jmp 0x36ab
{0x35d6,0x35db,Op::Test,{K::Mem,1,R::None,R::SI,R::None,5473},{K::Imm,1,R::None,R::None,R::None,32}}, // test byte ptr [si + 0x1561], 0x20
{0x35db,0x35dd,Op::Jne,{K::Imm,2,R::None,R::None,R::None,13818},{}}, // jne 0x35fa
{0x35dd,0x35e1,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5453}}, // mov al, byte ptr [si + 0x154d]
{0x35e1,0x35e3,Op::And,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,223}}, // and al, 0xdf
{0x35e3,0x35e4,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x35e4,0x35e5,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x35e5,0x35e6,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x35e6,0x35e8,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x35e8,0x35ed,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,176}}, // mov word ptr [bp + 2], 0xb0
{0x35ed,0x35ee,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x35ee,0x35f1,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-2},{}}, // push word ptr [bp - 2]
{0x35f1,0x35f4,Op::Call,{K::Imm,2,R::None,R::None,R::None,10942},{}}, // call 0x2abe
{0x35f4,0x35f7,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x35f7,0x35fa,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,14062},{}}, // jmp 0x36ee
{0x35fa,0x35fe,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,5313}}, // mov bl, byte ptr [si + 0x14c1]
{0x35fe,0x3600,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x3600,0x3604,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BX,R::None,6457}}, // mov al, byte ptr [bx + 0x1939]
{0x3604,0x3606,Op::Mov,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov ah, 0
{0x3606,0x3609,Op::Mov,{K::Reg,2,R::CX},{K::Imm,2,R::None,R::None,R::None,7}}, // mov cx, 7
{0x3609,0x360b,Op::Shl,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // shl ax, cl
{0x360b,0x360f,Op::Or,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BX,R::None,6441}}, // or al, byte ptr [bx + 0x1929]
{0x360f,0x3612,Op::Sub,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,8192}}, // sub ax, 0x2000
{0x3612,0x3615,Op::Mov,{K::Reg,2,R::CX},{K::Imm,2,R::None,R::None,R::None,5}}, // mov cx, 5
{0x3615,0x3617,Op::Sar,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // sar ax, cl
{0x3617,0x361b,Op::Mov,{K::Reg,1,R::CL},{K::Mem,1,R::None,R::BX,R::None,6393}}, // mov cl, byte ptr [bx + 0x18f9]
{0x361b,0x361d,Op::Mov,{K::Reg,1,R::CH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov ch, 0
{0x361d,0x361f,Op::Imul,{K::Reg,2,R::CX},{}}, // imul cx
{0x361f,0x3623,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,5333}}, // mov bl, byte ptr [si + 0x14d5]
{0x3623,0x3625,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x3625,0x3627,Op::Mov,{K::Reg,2,R::CX},{K::Reg,2,R::AX}}, // mov cx, ax
{0x3627,0x362b,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5373}}, // mov al, byte ptr [si + 0x14fd]
{0x362b,0x362c,Op::Cbw,{},{}}, // cwde 
{0x362c,0x362e,Op::Add,{K::Reg,2,R::BX},{K::Reg,2,R::AX}}, // add bx, ax
{0x362e,0x3630,Op::Mov,{K::Reg,2,R::AX},{K::Reg,2,R::CX}}, // mov ax, cx
{0x3630,0x3633,Op::Sub,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,24}}, // sub bx, 0x18
{0x3633,0x3636,Op::Add,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,12}}, // add bx, 0xc
{0x3636,0x3639,Op::Cmp,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,0}}, // cmp bx, 0
{0x3639,0x363b,Op::Jl,{K::Imm,2,R::None,R::None,R::None,13875},{}}, // jl 0x3633
{0x363b,0x363e,Op::Add,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,12}}, // add bx, 0xc
{0x363e,0x3641,Op::Sub,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,12}}, // sub bx, 0xc
{0x3641,0x3644,Op::Cmp,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,95}}, // cmp bx, 0x5f
{0x3644,0x3646,Op::Jg,{K::Imm,2,R::None,R::None,R::None,13886},{}}, // jg 0x363e
{0x3646,0x3648,Op::Add,{K::Reg,1,R::AH},{K::Reg,1,R::BL}}, // add ah, bl
{0x3648,0x364b,Op::Add,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,8}}, // add ax, 8
{0x364b,0x364e,Op::Mov,{K::Reg,2,R::CX},{K::Imm,2,R::None,R::None,R::None,4}}, // mov cx, 4
{0x364e,0x3650,Op::Sar,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // sar ax, cl
{0x3650,0x3653,Op::Sub,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,192}}, // sub ax, 0xc0
{0x3653,0x3656,Op::Add,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,192}}, // add ax, 0xc0
{0x3656,0x3659,Op::Cmp,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,0}}, // cmp ax, 0
{0x3659,0x365b,Op::Jl,{K::Imm,2,R::None,R::None,R::None,13907},{}}, // jl 0x3653
{0x365b,0x365e,Op::Add,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,192}}, // add ax, 0xc0
{0x365e,0x3661,Op::Sub,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,192}}, // sub ax, 0xc0
{0x3661,0x3664,Op::Cmp,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1535}}, // cmp ax, 0x5ff
{0x3664,0x3666,Op::Jg,{K::Imm,2,R::None,R::None,R::None,13918},{}}, // jg 0x365e
{0x3666,0x3668,Op::Mov,{K::Reg,2,R::DI},{K::Reg,2,R::AX}}, // mov di, ax
{0x3668,0x366b,Op::Mov,{K::Reg,2,R::CX},{K::Imm,2,R::None,R::None,R::None,4}}, // mov cx, 4
{0x366b,0x366d,Op::Shr,{K::Reg,2,R::DI},{K::Reg,1,R::CL}}, // shr di, cl
{0x366d,0x366f,Op::Mov,{K::Reg,2,R::DX},{K::Reg,2,R::DI}}, // mov dx, di
{0x366f,0x3673,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::DI,R::None,2525}}, // mov bl, byte ptr [di + 0x9dd]
{0x3673,0x3675,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x3675,0x3677,Op::Mov,{K::Reg,2,R::DI},{K::Reg,2,R::BX}}, // mov di, bx
{0x3677,0x367a,Op::Mov,{K::Reg,2,R::CX},{K::Imm,2,R::None,R::None,R::None,5}}, // mov cx, 5
{0x367a,0x367c,Op::Shl,{K::Reg,2,R::DI},{K::Reg,1,R::CL}}, // shl di, cl
{0x367c,0x367e,Op::Shl,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl ax, 1
{0x367e,0x3681,Op::And,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,31}}, // and ax, 0x1f
{0x3681,0x3683,Op::Add,{K::Reg,2,R::DI},{K::Reg,2,R::AX}}, // add di, ax
{0x3683,0x3687,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::DI,R::None,2045}}, // mov ax, word ptr [di + 0x7fd]
{0x3687,0x3689,Op::Mov,{K::Reg,2,R::DI},{K::Reg,2,R::DX}}, // mov di, dx
{0x3689,0x368d,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::DI,R::None,2429}}, // mov bl, byte ptr [di + 0x97d]
{0x368d,0x368f,Op::Dec,{K::Reg,1,R::BL},{}}, // dec bl
{0x368f,0x3691,Op::Or,{K::Reg,2,R::AX},{K::Reg,2,R::AX}}, // or ax, ax
{0x3691,0x3693,Op::Jge,{K::Imm,2,R::None,R::None,R::None,13973},{}}, // jge 0x3695
{0x3693,0x3695,Op::Inc,{K::Reg,1,R::BL},{}}, // inc bl
{0x3695,0x3697,Op::Or,{K::Reg,1,R::BL},{K::Reg,1,R::BL}}, // or bl, bl
{0x3697,0x3699,Op::Jge,{K::Imm,2,R::None,R::None,R::None,13981},{}}, // jge 0x369d
{0x3699,0x369b,Op::Inc,{K::Reg,1,R::BL},{}}, // inc bl
{0x369b,0x369d,Op::Sar,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // sar ax, 1
{0x369d,0x369f,Op::Shl,{K::Reg,1,R::BL},{K::Imm,1,R::None,R::None,R::None,1}}, // shl bl, 1
{0x369f,0x36a1,Op::Shl,{K::Reg,1,R::BL},{K::Imm,1,R::None,R::None,R::None,1}}, // shl bl, 1
{0x36a1,0x36a4,Op::And,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,3}}, // and ah, 3
{0x36a4,0x36a6,Op::Or,{K::Reg,1,R::AH},{K::Reg,1,R::BL}}, // or ah, bl
{0x36a6,0x36a9,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-14},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0xe], ax
{0x36a9,0x36ab,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,14008},{}}, // jmp 0x36b8
{0x36ab,0x36ad,Op::Mov,{K::Reg,2,R::BX},{K::Reg,2,R::SI}}, // mov bx, si
{0x36ad,0x36b1,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,5973}}, // mov ax, word ptr [bx + si + 0x1755]
{0x36b1,0x36b3,Op::Mov,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,6}}, // mov cl, 6
{0x36b3,0x36b5,Op::Shr,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // shr ax, cl
{0x36b5,0x36b8,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-14},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0xe], ax
{0x36b8,0x36bb,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,-14}}, // mov al, byte ptr [bp - 0xe]
{0x36bb,0x36bc,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x36bc,0x36bd,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x36bd,0x36be,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x36be,0x36c0,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x36c0,0x36c5,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,160}}, // mov word ptr [bp + 2], 0xa0
{0x36c5,0x36c6,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x36c6,0x36c9,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-2},{}}, // push word ptr [bp - 2]
{0x36c9,0x36cc,Op::Call,{K::Imm,2,R::None,R::None,R::None,10942},{}}, // call 0x2abe
{0x36cc,0x36cf,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x36cf,0x36d2,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,-13}}, // mov al, byte ptr [bp - 0xd]
{0x36d2,0x36d6,Op::Or,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5473}}, // or al, byte ptr [si + 0x1561]
{0x36d6,0x36da,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5453},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x154d], al
{0x36da,0x36db,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x36db,0x36dc,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x36dc,0x36dd,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x36dd,0x36df,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x36df,0x36e4,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,2},{K::Imm,2,R::None,R::None,R::None,176}}, // mov word ptr [bp + 2], 0xb0
{0x36e4,0x36e5,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x36e5,0x36e8,Op::Push,{K::Mem,2,R::None,R::BP,R::None,-2},{}}, // push word ptr [bp - 2]
{0x36e8,0x36eb,Op::Call,{K::Imm,2,R::None,R::None,R::None,10942},{}}, // call 0x2abe
{0x36eb,0x36ee,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x36ee,0x36f3,Op::And,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,254}}, // and byte ptr [si + 0x1539], 0xfe
{0x36f3,0x36f6,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,13135},{}}, // jmp 0x334f
{0x36f6,0x36f7,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x36f7,0x36f9,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x36f9,0x36fc,Op::Sub,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,10}}, // sub sp, 0xa
{0x36fc,0x36fd,Op::Push,{K::Reg,2,R::DS},{}}, // push ds
{0x36fd,0x36fe,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x36fe,0x36ff,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x36ff,0x3704,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-2},{K::Imm,2,R::None,R::None,R::None,0}}, // mov word ptr [bp - 2], 0
{0x3704,0x3707,Op::Mov,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,65535}}, // mov si, 0xffff
{0x3707,0x3708,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x3708,0x370b,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,20}}, // cmp si, 0x14
{0x370b,0x370d,Op::Je,{K::Imm,2,R::None,R::None,R::None,14145},{}}, // je 0x3741
{0x370d,0x3712,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5253},{K::Imm,1,R::None,R::None,R::None,0}}, // cmp byte ptr [si + 0x1485], 0
{0x3712,0x3714,Op::Je,{K::Imm,2,R::None,R::None,R::None,14087},{}}, // je 0x3707
{0x3714,0x3717,Op::Inc,{K::Mem,2,R::None,R::BP,R::None,-2},{}}, // inc word ptr [bp - 2]
{0x3717,0x3719,Op::Mov,{K::Reg,2,R::BX},{K::Reg,2,R::SI}}, // mov bx, si
{0x3719,0x371d,Op::Mov,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::SI,R::None,5313}}, // mov di, word ptr [si + 0x14c1]
{0x371d,0x3720,Op::And,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,15}}, // and di, 0xf
{0x3720,0x3723,Op::Mov,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,65535}}, // mov ax, 0xffff
{0x3723,0x3728,Op::Cmp,{K::Mem,1,R::None,R::DI,R::None,6521},{K::Imm,1,R::None,R::None,R::None,64}}, // cmp byte ptr [di + 0x1979], 0x40
{0x3728,0x372a,Op::Jge,{K::Imm,2,R::None,R::None,R::None,14126},{}}, // jge 0x372e
{0x372a,0x372e,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BX,R::SI,5853}}, // mov ax, word ptr [bx + si + 0x16dd]
{0x372e,0x3732,Op::Mov,{K::Reg,1,R::CL},{K::Mem,1,R::None,R::DI,R::None,6713}}, // mov cl, byte ptr [di + 0x1a39]
{0x3732,0x3734,Op::Mov,{K::Reg,1,R::CH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov ch, 0
{0x3734,0x3736,Op::Sub,{K::Reg,2,R::AX},{K::Reg,2,R::CX}}, // sub ax, cx
{0x3736,0x3738,Op::Jae,{K::Imm,2,R::None,R::None,R::None,14139},{}}, // jae 0x373b
{0x3738,0x373b,Op::Mov,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,0}}, // mov ax, 0
{0x373b,0x373f,Op::Mov,{K::Mem,2,R::None,R::BX,R::SI,6747},{K::Reg,2,R::AX}}, // mov word ptr [bx + si + 0x1a5b], ax
{0x373f,0x3741,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,14087},{}}, // jmp 0x3707
{0x3741,0x3744,Op::Mov,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,0}}, // mov ax, 0
{0x3744,0x3747,Op::Mov,{K::Reg,2,R::DX},{K::Imm,2,R::None,R::None,R::None,65535}}, // mov dx, 0xffff
{0x3747,0x374a,Op::Mov,{K::Reg,2,R::CX},{K::Imm,2,R::None,R::None,R::None,65535}}, // mov cx, 0xffff
{0x374a,0x374d,Op::Mov,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,65535}}, // mov si, 0xffff
{0x374d,0x374e,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x374e,0x3751,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,20}}, // cmp si, 0x14
{0x3751,0x3753,Op::Je,{K::Imm,2,R::None,R::None,R::None,14223},{}}, // je 0x378f
{0x3753,0x3758,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5253},{K::Imm,1,R::None,R::None,R::None,0}}, // cmp byte ptr [si + 0x1485], 0
{0x3758,0x375a,Op::Je,{K::Imm,2,R::None,R::None,R::None,14157},{}}, // je 0x374d
{0x375a,0x375c,Op::Mov,{K::Reg,2,R::BX},{K::Reg,2,R::SI}}, // mov bx, si
{0x375c,0x3760,Op::Mov,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::BX,R::SI,6747}}, // mov di, word ptr [bx + si + 0x1a5b]
{0x3760,0x3764,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,5293}}, // mov bl, byte ptr [si + 0x14ad]
{0x3764,0x3767,Op::Cmp,{K::Reg,1,R::BL},{K::Imm,1,R::None,R::None,R::None,255}}, // cmp bl, 0xff
{0x3767,0x3769,Op::Jne,{K::Imm,2,R::None,R::None,R::None,14196},{}}, // jne 0x3774
{0x3769,0x376b,Op::Cmp,{K::Reg,2,R::DI},{K::Reg,2,R::AX}}, // cmp di, ax
{0x376b,0x376d,Op::Jb,{K::Imm,2,R::None,R::None,R::None,14157},{}}, // jb 0x374d
{0x376d,0x376f,Op::Mov,{K::Reg,2,R::AX},{K::Reg,2,R::DI}}, // mov ax, di
{0x376f,0x3772,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-6},{K::Reg,2,R::SI}}, // mov word ptr [bp - 6], si
{0x3772,0x3774,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,14157},{}}, // jmp 0x374d
{0x3774,0x3779,Op::Cmp,{K::Mem,1,R::None,R::BX,R::None,3271},{K::Imm,1,R::None,R::None,R::None,0}}, // cmp byte ptr [bx + 0xcc7], 0
{0x3779,0x377b,Op::Je,{K::Imm,2,R::None,R::None,R::None,14212},{}}, // je 0x3784
{0x377b,0x377d,Op::Cmp,{K::Reg,2,R::DI},{K::Reg,2,R::CX}}, // cmp di, cx
{0x377d,0x377f,Op::Ja,{K::Imm,2,R::None,R::None,R::None,14212},{}}, // ja 0x3784
{0x377f,0x3781,Op::Mov,{K::Reg,2,R::CX},{K::Reg,2,R::DI}}, // mov cx, di
{0x3781,0x3784,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-8},{K::Reg,2,R::SI}}, // mov word ptr [bp - 8], si
{0x3784,0x3786,Op::Cmp,{K::Reg,2,R::DI},{K::Reg,2,R::DX}}, // cmp di, dx
{0x3786,0x3788,Op::Ja,{K::Imm,2,R::None,R::None,R::None,14157},{}}, // ja 0x374d
{0x3788,0x378a,Op::Mov,{K::Reg,2,R::DX},{K::Reg,2,R::DI}}, // mov dx, di
{0x378a,0x378d,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-4},{K::Reg,2,R::SI}}, // mov word ptr [bp - 4], si
{0x378d,0x378f,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,14157},{}}, // jmp 0x374d
{0x378f,0x3791,Op::Cmp,{K::Reg,2,R::AX},{K::Reg,2,R::DX}}, // cmp ax, dx
{0x3791,0x3793,Op::Jae,{K::Imm,2,R::None,R::None,R::None,14230},{}}, // jae 0x3796
{0x3793,0x3796,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,14358},{}}, // jmp 0x3816
{0x3796,0x3799,Op::Cmp,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,0}}, // cmp ax, 0
{0x3799,0x379b,Op::Je,{K::Imm,2,R::None,R::None,R::None,14358},{}}, // je 0x3816
{0x379b,0x379e,Op::Mov,{K::Reg,2,R::SI},{K::Mem,2,R::None,R::BP,R::None,-4}}, // mov si, word ptr [bp - 4]
{0x379e,0x37a1,Op::Mov,{K::Reg,2,R::BX},{K::Mem,2,R::None,R::BP,R::None,-6}}, // mov bx, word ptr [bp - 6]
{0x37a1,0x37a6,Op::Cmp,{K::Mem,1,R::None,R::BX,R::None,5273},{K::Imm,1,R::None,R::None,R::None,3}}, // cmp byte ptr [bx + 0x1499], 3
{0x37a6,0x37a8,Op::Jne,{K::Imm,2,R::None,R::None,R::None,14291},{}}, // jne 0x37d3
{0x37a8,0x37ab,Op::Mov,{K::Reg,2,R::SI},{K::Mem,2,R::None,R::BP,R::None,-8}}, // mov si, word ptr [bp - 8]
{0x37ab,0x37b0,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5273},{K::Imm,1,R::None,R::None,R::None,3}}, // cmp byte ptr [si + 0x1499], 3
{0x37b0,0x37b2,Op::Je,{K::Imm,2,R::None,R::None,R::None,14291},{}}, // je 0x37d3
{0x37b2,0x37b6,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,3289}}, // mov al, byte ptr [si + 0xcd9]
{0x37b6,0x37b9,Op::Mov,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,65535}}, // mov di, 0xffff
{0x37b9,0x37ba,Op::Inc,{K::Reg,2,R::DI},{}}, // inc di
{0x37ba,0x37bd,Op::Cmp,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,20}}, // cmp di, 0x14
{0x37bd,0x37bf,Op::Je,{K::Imm,2,R::None,R::None,R::None,14291},{}}, // je 0x37d3
{0x37bf,0x37c4,Op::Cmp,{K::Mem,1,R::None,R::DI,R::None,5253},{K::Imm,1,R::None,R::None,R::None,0}}, // cmp byte ptr [di + 0x1485], 0
{0x37c4,0x37c6,Op::Je,{K::Imm,2,R::None,R::None,R::None,14265},{}}, // je 0x37b9
{0x37c6,0x37ca,Op::Cmp,{K::Mem,1,R::None,R::DI,R::None,5293},{K::Reg,1,R::AL}}, // cmp byte ptr [di + 0x14ad], al
{0x37ca,0x37cc,Op::Jne,{K::Imm,2,R::None,R::None,R::None,14265},{}}, // jne 0x37b9
{0x37cc,0x37cd,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x37cd,0x37d0,Op::Call,{K::Imm,2,R::None,R::None,R::None,12583},{}}, // call 0x3127
{0x37d0,0x37d3,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x37d3,0x37d5,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x37d5,0x37d9,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,5293}}, // mov bl, byte ptr [si + 0x14ad]
{0x37d9,0x37da,Op::Push,{K::Reg,2,R::BX},{}}, // push bx
{0x37da,0x37db,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x37db,0x37de,Op::Call,{K::Imm,2,R::None,R::None,R::None,12583},{}}, // call 0x3127
{0x37de,0x37e1,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x37e1,0x37e2,Op::Pop,{K::Reg,2,R::BX},{}}, // pop bx
{0x37e2,0x37e5,Op::Mov,{K::Reg,2,R::SI},{K::Mem,2,R::None,R::BP,R::None,-6}}, // mov si, word ptr [bp - 6]
{0x37e5,0x37e9,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5293},{K::Reg,1,R::BL}}, // mov byte ptr [si + 0x14ad], bl
{0x37e9,0x37eb,Op::Mov,{K::Reg,2,R::DI},{K::Reg,2,R::BX}}, // mov di, bx
{0x37eb,0x37ef,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,5313}}, // mov bl, byte ptr [si + 0x14c1]
{0x37ef,0x37f3,Op::Inc,{K::Mem,1,R::None,R::BX,R::None,6713},{}}, // inc byte ptr [bx + 0x1a39]
{0x37f3,0x37f7,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6729},{K::Reg,1,R::BL}}, // mov byte ptr [di + 0x1a49], bl
{0x37f7,0x37fc,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5273},{K::Imm,1,R::None,R::None,R::None,3}}, // cmp byte ptr [si + 0x1499], 3
{0x37fc,0x37fe,Op::Jne,{K::Imm,2,R::None,R::None,R::None,14338},{}}, // jne 0x3802
{0x37fe,0x3802,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6732},{K::Reg,1,R::BL}}, // mov byte ptr [di + 0x1a4c], bl
{0x3802,0x3807,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,249}}, // mov byte ptr [si + 0x1539], 0xf9
{0x3807,0x3808,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3808,0x380b,Op::Call,{K::Imm,2,R::None,R::None,R::None,12676},{}}, // call 0x3184
{0x380b,0x380e,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x380e,0x3811,Op::Dec,{K::Mem,2,R::None,R::BP,R::None,-2},{}}, // dec word ptr [bp - 2]
{0x3811,0x3813,Op::Je,{K::Imm,2,R::None,R::None,R::None,14358},{}}, // je 0x3816
{0x3813,0x3816,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,14145},{}}, // jmp 0x3741
{0x3816,0x3817,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x3817,0x3818,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x3818,0x3819,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x3819,0x381b,Op::Mov,{K::Reg,2,R::SP},{K::Reg,2,R::BP}}, // mov sp, bp
{0x381b,0x381c,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x381c,0x381d,Op::Ret,{},{}}, // ret 
{0x381d,0x381e,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x381e,0x3820,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3820,0x3821,Op::Push,{K::Reg,2,R::DS},{}}, // push ds
{0x3821,0x3822,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3822,0x3823,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x3823,0x3826,Op::Push,{K::Mem,2,R::None,R::BP,R::None,4},{}}, // push word ptr [bp + 4]
{0x3826,0x3829,Op::Call,{K::Imm,2,R::None,R::None,R::None,14577},{}}, // call 0x38f1
{0x3829,0x382c,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x382c,0x382f,Op::Mov,{K::Reg,2,R::SI},{K::Mem,2,R::None,R::BP,R::None,4}}, // mov si, word ptr [bp + 4]
{0x382f,0x3831,Op::Mov,{K::Reg,2,R::BX},{K::Reg,2,R::SI}}, // mov bx, si
{0x3831,0x3833,Op::Shl,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl bx, 1
{0x3833,0x3837,Op::Mov,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::BX,R::None,5133}}, // mov di, word ptr [bx + 0x140d]
{0x3837,0x383b,Op::Mov,{K::Reg,2,R::DS},{K::Mem,2,R::None,R::BX,R::None,5173}}, // mov ds, word ptr [bx + 0x1435]
{0x383b,0x3840,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5273},{K::Imm,1,R::None,R::None,R::None,3}}, // mov byte ptr [si + 0x1499], 3
{0x3840,0x3843,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,8}}, // mov al, byte ptr [di + 8]
{0x3843,0x3846,Op::And,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,128}}, // and ax, 0x80
{0x3846,0x3848,Op::Mov,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,6}}, // mov cl, 6
{0x3848,0x384a,Op::Shr,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // shr ax, cl
{0x384a,0x384e,Op::Or,{K::Mem,1,R::None,R::SI,R::None,5493},{K::Reg,1,R::AL}}, // or byte ptr [si + 0x1575], al
{0x384e,0x384f,Op::Push,{K::Reg,2,R::BX},{}}, // push bx
{0x384f,0x3853,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,5493}}, // mov bl, byte ptr [si + 0x1575]
{0x3853,0x3855,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x3855,0x3859,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BX,R::None,3367}}, // mov al, byte ptr [bx + 0xd27]
{0x3859,0x385d,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5673},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x1629], al
{0x385d,0x3861,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BX,R::None,3371}}, // mov al, byte ptr [bx + 0xd2b]
{0x3861,0x3865,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,6373},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x18e5], al
{0x3865,0x3866,Op::Pop,{K::Reg,2,R::BX},{}}, // pop bx
{0x3866,0x3868,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,0}}, // mov al, 0
{0x3868,0x386b,Op::Mov,{K::Reg,1,R::AH},{K::Mem,1,R::None,R::DI,R::None,15}}, // mov ah, byte ptr [di + 0xf]
{0x386b,0x386d,Op::Mov,{K::Reg,1,R::DL},{K::Reg,1,R::AH}}, // mov dl, ah
{0x386d,0x3870,Op::And,{K::Reg,1,R::DL},{K::Imm,1,R::None,R::None,R::None,192}}, // and dl, 0xc0
{0x3870,0x3874,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,6013},{K::Reg,1,R::DL}}, // mov byte ptr [si + 0x177d], dl
{0x3874,0x3876,Op::Not,{K::Reg,1,R::AH},{}}, // not ah
{0x3876,0x3879,Op::And,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,63}}, // and ah, 0x3f
{0x3879,0x387b,Op::Shl,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl ax, 1
{0x387b,0x387d,Op::Shl,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl ax, 1
{0x387d,0x3881,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,6333},{K::Reg,2,R::AX}}, // mov word ptr [bx + 0x18bd], ax
{0x3881,0x3883,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,0}}, // mov al, 0
{0x3883,0x3886,Op::Mov,{K::Reg,1,R::AH},{K::Mem,1,R::None,R::DI,R::None,21}}, // mov ah, byte ptr [di + 0x15]
{0x3886,0x3888,Op::Mov,{K::Reg,1,R::DL},{K::Reg,1,R::AH}}, // mov dl, ah
{0x3888,0x388b,Op::And,{K::Reg,1,R::DL},{K::Imm,1,R::None,R::None,R::None,192}}, // and dl, 0xc0
{0x388b,0x388f,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,6033},{K::Reg,1,R::DL}}, // mov byte ptr [si + 0x1791], dl
{0x388f,0x3891,Op::Not,{K::Reg,1,R::AH},{}}, // not ah
{0x3891,0x3894,Op::And,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,63}}, // and ah, 0x3f
{0x3894,0x3896,Op::Shl,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl ax, 1
{0x3896,0x3898,Op::Shl,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl ax, 1
{0x3898,0x389c,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,6293},{K::Reg,2,R::AX}}, // mov word ptr [bx + 0x1895], ax
{0x389c,0x389f,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,14}}, // mov al, byte ptr [di + 0xe]
{0x389f,0x38a1,Op::Mov,{K::Reg,1,R::AH},{K::Reg,1,R::AL}}, // mov ah, al
{0x38a1,0x38a3,Op::And,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,240}}, // and al, 0xf0
{0x38a3,0x38a7,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,6053},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x17a5], al
{0x38a7,0x38a9,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,0}}, // mov al, 0
{0x38a9,0x38ab,Op::Mov,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,4}}, // mov cl, 4
{0x38ab,0x38ad,Op::Shl,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // shl ax, cl
{0x38ad,0x38b1,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,6253},{K::Reg,2,R::AX}}, // mov word ptr [bx + 0x186d], ax
{0x38b1,0x38b4,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,20}}, // mov al, byte ptr [di + 0x14]
{0x38b4,0x38b6,Op::Mov,{K::Reg,1,R::AH},{K::Reg,1,R::AL}}, // mov ah, al
{0x38b6,0x38b8,Op::And,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,240}}, // and al, 0xf0
{0x38b8,0x38bc,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,6073},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x17b9], al
{0x38bc,0x38be,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,0}}, // mov al, 0
{0x38be,0x38c0,Op::Mov,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,4}}, // mov cl, 4
{0x38c0,0x38c2,Op::Shl,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // shl ax, cl
{0x38c2,0x38c6,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,6213},{K::Reg,2,R::AX}}, // mov word ptr [bx + 0x1845], ax
{0x38c6,0x38c9,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,16}}, // mov al, byte ptr [di + 0x10]
{0x38c9,0x38cd,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,6093},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x17cd], al
{0x38cd,0x38d0,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,17}}, // mov al, byte ptr [di + 0x11]
{0x38d0,0x38d4,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,6133},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x17f5], al
{0x38d4,0x38d7,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,22}}, // mov al, byte ptr [di + 0x16]
{0x38d7,0x38db,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,6113},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x17e1], al
{0x38db,0x38de,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,23}}, // mov al, byte ptr [di + 0x17]
{0x38de,0x38e2,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,6153},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x1809], al
{0x38e2,0x38e5,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,24}}, // mov al, byte ptr [di + 0x18]
{0x38e5,0x38e8,Op::Mov,{K::Reg,1,R::AH},{K::Mem,1,R::None,R::DI,R::None,18}}, // mov ah, byte ptr [di + 0x12]
{0x38e8,0x38ec,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,6173},{K::Reg,2,R::AX}}, // mov word ptr [bx + 0x181d], ax
{0x38ec,0x38ed,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x38ed,0x38ee,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x38ee,0x38ef,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x38ef,0x38f0,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x38f0,0x38f1,Op::Ret,{},{}}, // ret 
{0x38f1,0x38f2,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x38f2,0x38f4,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x38f4,0x38f5,Op::Push,{K::Reg,2,R::DS},{}}, // push ds
{0x38f5,0x38f6,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x38f6,0x38f7,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x38f7,0x38fa,Op::Mov,{K::Reg,2,R::SI},{K::Mem,2,R::None,R::BP,R::None,4}}, // mov si, word ptr [bp + 4]
{0x38fa,0x38fc,Op::Mov,{K::Reg,2,R::BX},{K::Reg,2,R::SI}}, // mov bx, si
{0x38fc,0x38fe,Op::Shl,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl bx, 1
{0x38fe,0x3902,Op::Mov,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::BX,R::None,5133}}, // mov di, word ptr [bx + 0x140d]
{0x3902,0x3906,Op::Mov,{K::Reg,2,R::DS},{K::Mem,2,R::None,R::BX,R::None,5173}}, // mov ds, word ptr [bx + 0x1435]
{0x3906,0x390b,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5473},{K::Imm,1,R::None,R::None,R::None,32}}, // mov byte ptr [si + 0x1561], 0x20
{0x390b,0x3910,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5273},{K::Imm,1,R::None,R::None,R::None,0}}, // mov byte ptr [si + 0x1499], 0
{0x3910,0x3916,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,5213},{K::Imm,2,R::None,R::None,R::None,65535}}, // mov word ptr [bx + 0x145d], 0xffff
{0x3916,0x391c,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,5853},{K::Imm,2,R::None,R::None,R::None,32767}}, // mov word ptr [bx + 0x16dd], 0x7fff
{0x391c,0x391e,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,0}}, // mov al, 0
{0x391e,0x3921,Op::Mov,{K::Reg,1,R::AH},{K::Mem,1,R::None,R::DI,R::None,8}}, // mov ah, byte ptr [di + 8]
{0x3921,0x3923,Op::Mov,{K::Reg,1,R::DL},{K::Reg,1,R::AH}}, // mov dl, ah
{0x3923,0x3926,Op::And,{K::Reg,1,R::DL},{K::Imm,1,R::None,R::None,R::None,1}}, // and dl, 1
{0x3926,0x392a,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5493},{K::Reg,1,R::DL}}, // mov byte ptr [si + 0x1575], dl
{0x392a,0x392c,Op::Mov,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,4}}, // mov cl, 4
{0x392c,0x392e,Op::Shl,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // shl ax, cl
{0x392e,0x3932,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,5813},{K::Reg,2,R::AX}}, // mov word ptr [bx + 0x16b5], ax
{0x3932,0x3934,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,0}}, // mov al, 0
{0x3934,0x3937,Op::Mov,{K::Reg,1,R::AH},{K::Mem,1,R::None,R::DI,R::None,4}}, // mov ah, byte ptr [di + 4]
{0x3937,0x3939,Op::Mov,{K::Reg,1,R::DL},{K::Reg,1,R::AH}}, // mov dl, ah
{0x3939,0x393c,Op::And,{K::Reg,1,R::DL},{K::Imm,1,R::None,R::None,R::None,192}}, // and dl, 0xc0
{0x393c,0x3940,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5513},{K::Reg,1,R::DL}}, // mov byte ptr [si + 0x1589], dl
{0x3940,0x3942,Op::Not,{K::Reg,1,R::AH},{}}, // not ah
{0x3942,0x3945,Op::And,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,63}}, // and ah, 0x3f
{0x3945,0x3947,Op::Shl,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl ax, 1
{0x3947,0x3949,Op::Shl,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl ax, 1
{0x3949,0x394d,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,5933},{K::Reg,2,R::AX}}, // mov word ptr [bx + 0x172d], ax
{0x394d,0x394f,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,0}}, // mov al, 0
{0x394f,0x3952,Op::Mov,{K::Reg,1,R::AH},{K::Mem,1,R::None,R::DI,R::None,10}}, // mov ah, byte ptr [di + 0xa]
{0x3952,0x3954,Op::Mov,{K::Reg,1,R::DL},{K::Reg,1,R::AH}}, // mov dl, ah
{0x3954,0x3957,Op::And,{K::Reg,1,R::DL},{K::Imm,1,R::None,R::None,R::None,192}}, // and dl, 0xc0
{0x3957,0x395b,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5533},{K::Reg,1,R::DL}}, // mov byte ptr [si + 0x159d], dl
{0x395b,0x395d,Op::Not,{K::Reg,1,R::AH},{}}, // not ah
{0x395d,0x3960,Op::And,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,63}}, // and ah, 0x3f
{0x3960,0x3962,Op::Shl,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl ax, 1
{0x3962,0x3964,Op::Shl,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl ax, 1
{0x3964,0x3968,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,5893},{K::Reg,2,R::AX}}, // mov word ptr [bx + 0x1705], ax
{0x3968,0x396b,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,3}}, // mov al, byte ptr [di + 3]
{0x396b,0x396d,Op::Mov,{K::Reg,1,R::AH},{K::Reg,1,R::AL}}, // mov ah, al
{0x396d,0x396f,Op::And,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,240}}, // and al, 0xf0
{0x396f,0x3973,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5553},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x15b1], al
{0x3973,0x3975,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,0}}, // mov al, 0
{0x3975,0x3977,Op::Mov,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,4}}, // mov cl, 4
{0x3977,0x3979,Op::Shl,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // shl ax, cl
{0x3979,0x397d,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,5773},{K::Reg,2,R::AX}}, // mov word ptr [bx + 0x168d], ax
{0x397d,0x3980,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,9}}, // mov al, byte ptr [di + 9]
{0x3980,0x3982,Op::Mov,{K::Reg,1,R::AH},{K::Reg,1,R::AL}}, // mov ah, al
{0x3982,0x3984,Op::And,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,240}}, // and al, 0xf0
{0x3984,0x3988,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5573},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x15c5], al
{0x3988,0x398a,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,0}}, // mov al, 0
{0x398a,0x398c,Op::Mov,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,4}}, // mov cl, 4
{0x398c,0x398e,Op::Shl,{K::Reg,2,R::AX},{K::Reg,1,R::CL}}, // shl ax, cl
{0x398e,0x3992,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,5733},{K::Reg,2,R::AX}}, // mov word ptr [bx + 0x1665], ax
{0x3992,0x3995,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,5}}, // mov al, byte ptr [di + 5]
{0x3995,0x3999,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5593},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x15d9], al
{0x3999,0x399c,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,6}}, // mov al, byte ptr [di + 6]
{0x399c,0x39a0,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5633},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x1601], al
{0x39a0,0x39a3,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,11}}, // mov al, byte ptr [di + 0xb]
{0x39a3,0x39a7,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5613},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x15ed], al
{0x39a7,0x39aa,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,12}}, // mov al, byte ptr [di + 0xc]
{0x39aa,0x39ae,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5653},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x1615], al
{0x39ae,0x39b1,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::DI,R::None,13}}, // mov al, byte ptr [di + 0xd]
{0x39b1,0x39b4,Op::Mov,{K::Reg,1,R::AH},{K::Mem,1,R::None,R::DI,R::None,7}}, // mov ah, byte ptr [di + 7]
{0x39b4,0x39b8,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,5693},{K::Reg,2,R::AX}}, // mov word ptr [bx + 0x163d], ax
{0x39b8,0x39bc,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,5493}}, // mov al, byte ptr [si + 0x1575]
{0x39bc,0x39be,Op::Or,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,2}}, // or al, 2
{0x39be,0x39c2,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5673},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x1629], al
{0x39c2,0x39c7,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Imm,1,R::None,R::None,R::None,249}}, // mov byte ptr [si + 0x1539], 0xf9
{0x39c7,0x39c8,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x39c8,0x39c9,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x39c9,0x39ca,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x39ca,0x39cb,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x39cb,0x39cc,Op::Ret,{},{}}, // ret 
{0x39cc,0x39cd,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x39cd,0x39cf,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x39cf,0x39d0,Op::Push,{K::Reg,2,R::DS},{}}, // push ds
{0x39d0,0x39d1,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x39d1,0x39d2,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x39d2,0x39d5,Op::Mov,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,65535}}, // mov si, 0xffff
{0x39d5,0x39d8,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,6}}, // mov al, byte ptr [bp + 6]
{0x39d8,0x39db,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::BP,R::None,4}}, // mov bl, byte ptr [bp + 4]
{0x39db,0x39dc,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x39dc,0x39df,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,20}}, // cmp si, 0x14
{0x39df,0x39e1,Op::Je,{K::Imm,2,R::None,R::None,R::None,14890},{}}, // je 0x3a2a
{0x39e1,0x39e6,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5253},{K::Imm,1,R::None,R::None,R::None,1}}, // cmp byte ptr [si + 0x1485], 1
{0x39e6,0x39e8,Op::Jne,{K::Imm,2,R::None,R::None,R::None,14811},{}}, // jne 0x39db
{0x39e8,0x39ec,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5353},{K::Reg,1,R::AL}}, // cmp byte ptr [si + 0x14e9], al
{0x39ec,0x39ee,Op::Jne,{K::Imm,2,R::None,R::None,R::None,14811},{}}, // jne 0x39db
{0x39ee,0x39f2,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5313},{K::Reg,1,R::BL}}, // cmp byte ptr [si + 0x14c1], bl
{0x39f2,0x39f4,Op::Jne,{K::Imm,2,R::None,R::None,R::None,14811},{}}, // jne 0x39db
{0x39f4,0x39f6,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x39f6,0x39fb,Op::Cmp,{K::Mem,1,R::None,R::BX,R::None,6505},{K::Imm,1,R::None,R::None,R::None,64}}, // cmp byte ptr [bx + 0x1969], 0x40
{0x39fb,0x39fd,Op::Jge,{K::Imm,2,R::None,R::None,R::None,14883},{}}, // jge 0x3a23
{0x39fd,0x3a02,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5273},{K::Imm,1,R::None,R::None,R::None,3}}, // cmp byte ptr [si + 0x1499], 3
{0x3a02,0x3a04,Op::Je,{K::Imm,2,R::None,R::None,R::None,14859},{}}, // je 0x3a0b
{0x3a04,0x3a09,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5273},{K::Imm,1,R::None,R::None,R::None,0}}, // cmp byte ptr [si + 0x1499], 0
{0x3a09,0x3a0b,Op::Jne,{K::Imm,2,R::None,R::None,R::None,14873},{}}, // jne 0x3a19
{0x3a0b,0x3a0c,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3a0c,0x3a0f,Op::Call,{K::Imm,2,R::None,R::None,R::None,12583},{}}, // call 0x3127
{0x3a0f,0x3a12,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x3a12,0x3a17,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5253},{K::Imm,1,R::None,R::None,R::None,0}}, // mov byte ptr [si + 0x1485], 0
{0x3a17,0x3a19,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,14805},{}}, // jmp 0x39d5
{0x3a19,0x3a1b,Op::Mov,{K::Reg,2,R::BX},{K::Reg,2,R::SI}}, // mov bx, si
{0x3a1b,0x3a21,Op::Mov,{K::Mem,2,R::None,R::BX,R::SI,5213},{K::Imm,2,R::None,R::None,R::None,1}}, // mov word ptr [bx + si + 0x145d], 1
{0x3a21,0x3a23,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,14805},{}}, // jmp 0x39d5
{0x3a23,0x3a28,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5413},{K::Imm,1,R::None,R::None,R::None,1}}, // mov byte ptr [si + 0x1525], 1
{0x3a28,0x3a2a,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,14805},{}}, // jmp 0x39d5
{0x3a2a,0x3a2b,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x3a2b,0x3a2c,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x3a2c,0x3a2d,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x3a2d,0x3a2e,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3a2e,0x3a2f,Op::Ret,{},{}}, // ret 
{0x3a2f,0x3a30,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3a30,0x3a32,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3a32,0x3a33,Op::Push,{K::Reg,2,R::DS},{}}, // push ds
{0x3a33,0x3a34,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3a34,0x3a35,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x3a35,0x3a38,Op::Mov,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::BP,R::None,4}}, // mov di, word ptr [bp + 4]
{0x3a38,0x3a3a,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x3a3a,0x3a3e,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::DI,R::None,6537}}, // mov bl, byte ptr [di + 0x1989]
{0x3a3e,0x3a41,Op::Cmp,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,9}}, // cmp di, 9
{0x3a41,0x3a43,Op::Jne,{K::Imm,2,R::None,R::None,R::None,14945},{}}, // jne 0x3a61
{0x3a43,0x3a46,Op::Mov,{K::Reg,2,R::SI},{K::Mem,2,R::None,R::BP,R::None,6}}, // mov si, word ptr [bp + 6]
{0x3a46,0x3a4a,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,6585}}, // mov bl, byte ptr [si + 0x19b9]
{0x3a4a,0x3a4d,Op::Cmp,{K::Reg,1,R::BL},{K::Imm,1,R::None,R::None,R::None,255}}, // cmp bl, 0xff
{0x3a4d,0x3a4f,Op::Jne,{K::Imm,2,R::None,R::None,R::None,14945},{}}, // jne 0x3a61
{0x3a4f,0x3a52,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BP,R::None,6}}, // mov ax, word ptr [bp + 6]
{0x3a52,0x3a54,Op::Mov,{K::Reg,1,R::AH},{K::Imm,1,R::None,R::None,R::None,127}}, // mov ah, 0x7f
{0x3a54,0x3a55,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3a55,0x3a58,Op::Call,{K::Imm,2,R::None,R::None,R::None,11430},{}}, // call 0x2ca6
{0x3a58,0x3a5b,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x3a5b,0x3a5d,Op::Mov,{K::Reg,2,R::BX},{K::Reg,2,R::AX}}, // mov bx, ax
{0x3a5d,0x3a61,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,6585},{K::Reg,1,R::BL}}, // mov byte ptr [si + 0x19b9], bl
{0x3a61,0x3a64,Op::Cmp,{K::Reg,1,R::BL},{K::Imm,1,R::None,R::None,R::None,255}}, // cmp bl, 0xff
{0x3a64,0x3a66,Op::Jne,{K::Imm,2,R::None,R::None,R::None,14953},{}}, // jne 0x3a69
{0x3a66,0x3a69,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15129},{}}, // jmp 0x3b19
{0x3a69,0x3a6b,Op::Shl,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl bx, 1
{0x3a6b,0x3a6f,Op::Lds,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::None,R::None,5115}}, // lds di, ptr [0x13fb]
{0x3a6f,0x3a73,Op::Add,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::BX,R::None,4155}}, // add di, word ptr [bx + 0x103b]
{0x3a73,0x3a78,Op::Add,{K::Mem,2,R::None,R::None,R::None,3383},{K::Imm,2,R::None,R::None,R::None,1}}, // add word ptr [0xd37], 1
{0x3a78,0x3a7d,Op::Adc,{K::Mem,2,R::None,R::None,R::None,3385},{K::Imm,2,R::None,R::None,R::None,0}}, // adc word ptr [0xd39], 0
{0x3a7d,0x3a80,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::None,R::None,3383}}, // mov ax, word ptr [0xd37]
{0x3a80,0x3a84,Op::Mov,{K::Reg,2,R::DX},{K::Mem,2,R::None,R::None,R::None,3385}}, // mov dx, word ptr [0xd39]
{0x3a84,0x3a88,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,3387},{K::Reg,2,R::AX}}, // mov word ptr [bx + 0xd3b], ax
{0x3a88,0x3a8c,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,3771},{K::Reg,2,R::DX}}, // mov word ptr [bx + 0xebb], dx
{0x3a8c,0x3a8f,Op::Mov,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,0}}, // mov si, 0
{0x3a8f,0x3a94,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5253},{K::Imm,1,R::None,R::None,R::None,0}}, // cmp byte ptr [si + 0x1485], 0
{0x3a94,0x3a96,Op::Je,{K::Imm,2,R::None,R::None,R::None,15006},{}}, // je 0x3a9e
{0x3a96,0x3a97,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x3a97,0x3a9a,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,20}}, // cmp si, 0x14
{0x3a9a,0x3a9c,Op::Jne,{K::Imm,2,R::None,R::None,R::None,14991},{}}, // jne 0x3a8f
{0x3a9c,0x3a9e,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15129},{}}, // jmp 0x3b19
{0x3a9e,0x3aa1,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BP,R::None,4}}, // mov ax, word ptr [bp + 4]
{0x3aa1,0x3aa5,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5313},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x14c1], al
{0x3aa5,0x3aa8,Op::Mov,{K::Reg,2,R::DX},{K::Mem,2,R::None,R::BP,R::None,6}}, // mov dx, word ptr [bp + 6]
{0x3aa8,0x3aac,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5353},{K::Reg,1,R::DL}}, // mov byte ptr [si + 0x14e9], dl
{0x3aac,0x3aae,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,0}}, // mov al, 0
{0x3aae,0x3ab1,Op::Mov,{K::Reg,1,R::CL},{K::Mem,1,R::None,R::DI,R::None,2}}, // mov cl, byte ptr [di + 2]
{0x3ab1,0x3ab4,Op::Mov,{K::Reg,2,R::BX},{K::Mem,2,R::None,R::BP,R::None,4}}, // mov bx, word ptr [bp + 4]
{0x3ab4,0x3ab7,Op::Cmp,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,9}}, // cmp bx, 9
{0x3ab7,0x3ab9,Op::Je,{K::Imm,2,R::None,R::None,R::None,15037},{}}, // je 0x3abd
{0x3ab9,0x3abb,Op::Mov,{K::Reg,1,R::AL},{K::Reg,1,R::CL}}, // mov al, cl
{0x3abb,0x3abd,Op::Mov,{K::Reg,1,R::CL},{K::Reg,1,R::DL}}, // mov cl, dl
{0x3abd,0x3ac1,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5333},{K::Reg,1,R::CL}}, // mov byte ptr [si + 0x14d5], cl
{0x3ac1,0x3ac5,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5373},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x14fd], al
{0x3ac5,0x3ac8,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::BP,R::None,8}}, // mov ax, word ptr [bp + 8]
{0x3ac8,0x3aca,Op::Shr,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,1}}, // shr al, 1
{0x3aca,0x3acc,Op::Shr,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,1}}, // shr al, 1
{0x3acc,0x3ace,Op::Shr,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,1}}, // shr al, 1
{0x3ace,0x3ad1,Op::Mov,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,3111}}, // mov bx, 0xc27
{0x3ad1,0x3ad3,Op::Xlatb,{},{}}, // xlatb 
{0x3ad3,0x3ad7,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5393},{K::Reg,1,R::AL}}, // mov byte ptr [si + 0x1511], al
{0x3ad7,0x3ad9,Op::Mov,{K::Reg,2,R::BX},{K::Reg,2,R::SI}}, // mov bx, si
{0x3ad9,0x3adb,Op::Shl,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl bx, 1
{0x3adb,0x3adf,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,5133},{K::Reg,2,R::DI}}, // mov word ptr [bx + 0x140d], di
{0x3adf,0x3ae3,Op::Mov,{K::Mem,2,R::None,R::BX,R::None,5173},{K::Reg,2,R::DS}}, // mov word ptr [bx + 0x1435], ds
{0x3ae3,0x3ae8,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5253},{K::Imm,1,R::None,R::None,R::None,1}}, // mov byte ptr [si + 0x1485], 1
{0x3ae8,0x3aed,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5413},{K::Imm,1,R::None,R::None,R::None,0}}, // mov byte ptr [si + 0x1525], 0
{0x3aed,0x3aef,Op::Mov,{K::Reg,2,R::AX},{K::Mem,2,R::None,R::DI,R::None,0}}, // mov ax, word ptr [di]
{0x3aef,0x3af2,Op::Cmp,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,25}}, // cmp ax, 0x19
{0x3af2,0x3af4,Op::Je,{K::Imm,2,R::None,R::None,R::None,15106},{}}, // je 0x3b02
{0x3af4,0x3af7,Op::Cmp,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,14}}, // cmp ax, 0xe
{0x3af7,0x3af9,Op::Jne,{K::Imm,2,R::None,R::None,R::None,15115},{}}, // jne 0x3b0b
{0x3af9,0x3afa,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3afa,0x3afd,Op::Call,{K::Imm,2,R::None,R::None,R::None,14577},{}}, // call 0x38f1
{0x3afd,0x3b00,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x3b00,0x3b02,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15117},{}}, // jmp 0x3b0d
{0x3b02,0x3b03,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3b03,0x3b06,Op::Call,{K::Imm,2,R::None,R::None,R::None,14365},{}}, // call 0x381d
{0x3b06,0x3b09,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x3b09,0x3b0b,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15117},{}}, // jmp 0x3b0d
{0x3b0b,0x3b0d,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15129},{}}, // jmp 0x3b19
{0x3b0d,0x3b12,Op::Mov,{K::Mem,1,R::None,R::SI,R::None,5293},{K::Imm,1,R::None,R::None,R::None,255}}, // mov byte ptr [si + 0x14ad], 0xff
{0x3b12,0x3b13,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3b13,0x3b16,Op::Call,{K::Imm,2,R::None,R::None,R::None,12421},{}}, // call 0x3085
{0x3b16,0x3b19,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x3b19,0x3b1a,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x3b1a,0x3b1b,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x3b1b,0x3b1c,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x3b1c,0x3b1d,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3b1d,0x3b1e,Op::Ret,{},{}}, // ret 
{0x3b1e,0x3b1f,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3b1f,0x3b21,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3b21,0x3b22,Op::Push,{K::Reg,2,R::DS},{}}, // push ds
{0x3b22,0x3b23,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3b23,0x3b24,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x3b24,0x3b27,Op::Mov,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,0}}, // mov si, 0
{0x3b27,0x3b2c,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5253},{K::Imm,1,R::None,R::None,R::None,0}}, // cmp byte ptr [si + 0x1485], 0
{0x3b2c,0x3b2e,Op::Je,{K::Imm,2,R::None,R::None,R::None,15177},{}}, // je 0x3b49
{0x3b2e,0x3b31,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BP,R::None,4}}, // mov al, byte ptr [bp + 4]
{0x3b31,0x3b35,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5313},{K::Reg,1,R::AL}}, // cmp byte ptr [si + 0x14c1], al
{0x3b35,0x3b37,Op::Jne,{K::Imm,2,R::None,R::None,R::None,15177},{}}, // jne 0x3b49
{0x3b37,0x3b3c,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5413},{K::Imm,1,R::None,R::None,R::None,0}}, // cmp byte ptr [si + 0x1525], 0
{0x3b3c,0x3b3e,Op::Je,{K::Imm,2,R::None,R::None,R::None,15177},{}}, // je 0x3b49
{0x3b3e,0x3b42,Op::Push,{K::Mem,2,R::None,R::SI,R::None,5333},{}}, // push word ptr [si + 0x14d5]
{0x3b42,0x3b43,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x3b43,0x3b46,Op::Call,{K::Imm,2,R::None,R::None,R::None,14796},{}}, // call 0x39cc
{0x3b46,0x3b49,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,4}}, // add sp, 4
{0x3b49,0x3b4a,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x3b4a,0x3b4d,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,20}}, // cmp si, 0x14
{0x3b4d,0x3b4f,Op::Jne,{K::Imm,2,R::None,R::None,R::None,15143},{}}, // jne 0x3b27
{0x3b4f,0x3b50,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x3b50,0x3b51,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x3b51,0x3b52,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x3b52,0x3b53,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3b53,0x3b54,Op::Ret,{},{}}, // ret 
{0x3b54,0x3b55,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3b55,0x3b57,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3b57,0x3b58,Op::Push,{K::Reg,2,R::DS},{}}, // push ds
{0x3b58,0x3b59,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3b59,0x3b5a,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x3b5a,0x3b5d,Op::Mov,{K::Reg,2,R::SI},{K::Mem,2,R::None,R::BP,R::None,6}}, // mov si, word ptr [bp + 6]
{0x3b5d,0x3b61,Op::And,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,255}}, // and si, 0xff
{0x3b61,0x3b64,Op::Mov,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::BP,R::None,4}}, // mov di, word ptr [bp + 4]
{0x3b64,0x3b66,Op::Mov,{K::Reg,2,R::AX},{K::Reg,2,R::DI}}, // mov ax, di
{0x3b66,0x3b69,Op::And,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,15}}, // and di, 0xf
{0x3b69,0x3b6c,Op::And,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,240}}, // and ax, 0xf0
{0x3b6c,0x3b6e,Op::Mov,{K::Reg,1,R::CH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov ch, 0
{0x3b6e,0x3b71,Op::Mov,{K::Reg,1,R::CL},{K::Mem,1,R::None,R::BP,R::None,8}}, // mov cl, byte ptr [bp + 8]
{0x3b71,0x3b74,Op::Cmp,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,176}}, // cmp ax, 0xb0
{0x3b74,0x3b76,Op::Je,{K::Imm,2,R::None,R::None,R::None,15296},{}}, // je 0x3bc0
{0x3b76,0x3b79,Op::Cmp,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,192}}, // cmp ax, 0xc0
{0x3b79,0x3b7b,Op::Je,{K::Imm,2,R::None,R::None,R::None,15341},{}}, // je 0x3bed
{0x3b7b,0x3b7e,Op::Cmp,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,224}}, // cmp ax, 0xe0
{0x3b7e,0x3b80,Op::Je,{K::Imm,2,R::None,R::None,R::None,15281},{}}, // je 0x3bb1
{0x3b80,0x3b83,Op::Cmp,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,128}}, // cmp ax, 0x80
{0x3b83,0x3b85,Op::Je,{K::Imm,2,R::None,R::None,R::None,15268},{}}, // je 0x3ba4
{0x3b85,0x3b88,Op::Cmp,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,144}}, // cmp ax, 0x90
{0x3b88,0x3b8a,Op::Jne,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // jne 0x3bac
{0x3b8a,0x3b8d,Op::Cmp,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,0}}, // cmp di, 0
{0x3b8d,0x3b8f,Op::Jb,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // jb 0x3bac
{0x3b8f,0x3b92,Op::Cmp,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,15}}, // cmp di, 0xf
{0x3b92,0x3b94,Op::Ja,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // ja 0x3bac
{0x3b94,0x3b96,Op::Jcxz,{K::Imm,2,R::None,R::None,R::None,15268},{}}, // jcxz 0x3ba4
{0x3b96,0x3b97,Op::Push,{K::Reg,2,R::CX},{}}, // push cx
{0x3b97,0x3b98,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3b98,0x3b99,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x3b99,0x3b9c,Op::Call,{K::Imm,2,R::None,R::None,R::None,14895},{}}, // call 0x3a2f
{0x3b9c,0x3b9f,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x3b9f,0x3ba0,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x3ba0,0x3ba1,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x3ba1,0x3ba2,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x3ba2,0x3ba3,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3ba3,0x3ba4,Op::Ret,{},{}}, // ret 
{0x3ba4,0x3ba5,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3ba5,0x3ba6,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x3ba6,0x3ba9,Op::Call,{K::Imm,2,R::None,R::None,R::None,14796},{}}, // call 0x39cc
{0x3ba9,0x3bac,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,4}}, // add sp, 4
{0x3bac,0x3bad,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x3bad,0x3bae,Op::Pop,{K::Reg,2,R::SI},{}}, // pop si
{0x3bae,0x3baf,Op::Pop,{K::Reg,2,R::DS},{}}, // pop ds
{0x3baf,0x3bb0,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3bb0,0x3bb1,Op::Ret,{},{}}, // ret 
{0x3bb1,0x3bb3,Op::Mov,{K::Reg,2,R::AX},{K::Reg,2,R::SI}}, // mov ax, si
{0x3bb3,0x3bb7,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6441},{K::Reg,1,R::AL}}, // mov byte ptr [di + 0x1929], al
{0x3bb7,0x3bbb,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6457},{K::Reg,1,R::CL}}, // mov byte ptr [di + 0x1939], cl
{0x3bbb,0x3bbd,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,1}}, // mov al, 1
{0x3bbd,0x3bc0,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15443},{}}, // jmp 0x3c53
{0x3bc0,0x3bc3,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,114}}, // cmp si, 0x72
{0x3bc3,0x3bc5,Op::Je,{K::Imm,2,R::None,R::None,R::None,15364},{}}, // je 0x3c04
{0x3bc5,0x3bc8,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,112}}, // cmp si, 0x70
{0x3bc8,0x3bca,Op::Je,{K::Imm,2,R::None,R::None,R::None,15370},{}}, // je 0x3c0a
{0x3bca,0x3bcd,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,113}}, // cmp si, 0x71
{0x3bcd,0x3bcf,Op::Jne,{K::Imm,2,R::None,R::None,R::None,15376},{}}, // jne 0x3c10
{0x3bcf,0x3bd3,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::DI,R::None,6537}}, // mov bl, byte ptr [di + 0x1989]
{0x3bd3,0x3bd6,Op::Cmp,{K::Reg,1,R::BL},{K::Imm,1,R::None,R::None,R::None,255}}, // cmp bl, 0xff
{0x3bd6,0x3bd8,Op::Je,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // je 0x3bac
{0x3bd8,0x3bda,Op::Mov,{K::Reg,1,R::BH},{K::Imm,1,R::None,R::None,R::None,0}}, // mov bh, 0
{0x3bda,0x3bde,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::BX,R::None,4923}}, // mov al, byte ptr [bx + 0x133b]
{0x3bde,0x3be0,Op::And,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,191}}, // and al, 0xbf
{0x3be0,0x3be3,Op::Cmp,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,64}}, // cmp cl, 0x40
{0x3be3,0x3be5,Op::Jl,{K::Imm,2,R::None,R::None,R::None,15335},{}}, // jl 0x3be7
{0x3be5,0x3be7,Op::Or,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,64}}, // or al, 0x40
{0x3be7,0x3beb,Op::Mov,{K::Mem,1,R::None,R::BX,R::None,4923},{K::Reg,1,R::AL}}, // mov byte ptr [bx + 0x133b], al
{0x3beb,0x3bed,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // jmp 0x3bac
{0x3bed,0x3bef,Op::Mov,{K::Reg,2,R::AX},{K::Reg,2,R::SI}}, // mov ax, si
{0x3bef,0x3bf3,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6569},{K::Reg,1,R::AL}}, // mov byte ptr [di + 0x19a9], al
{0x3bf3,0x3bf7,Op::Mov,{K::Reg,1,R::AH},{K::Mem,1,R::None,R::DI,R::None,6553}}, // mov ah, byte ptr [di + 0x1999]
{0x3bf7,0x3bf8,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3bf8,0x3bfb,Op::Call,{K::Imm,2,R::None,R::None,R::None,11430},{}}, // call 0x2ca6
{0x3bfb,0x3bfe,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x3bfe,0x3c02,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6537},{K::Reg,1,R::AL}}, // mov byte ptr [di + 0x1989], al
{0x3c02,0x3c04,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // jmp 0x3bac
{0x3c04,0x3c08,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6553},{K::Reg,1,R::CL}}, // mov byte ptr [di + 0x1999], cl
{0x3c08,0x3c0a,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // jmp 0x3bac
{0x3c0a,0x3c0e,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6521},{K::Reg,1,R::CL}}, // mov byte ptr [di + 0x1979], cl
{0x3c0e,0x3c10,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // jmp 0x3bac
{0x3c10,0x3c12,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,128}}, // mov al, 0x80
{0x3c12,0x3c15,Op::Mov,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,6489}}, // mov bx, 0x1959
{0x3c15,0x3c18,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,1}}, // cmp si, 1
{0x3c18,0x3c1a,Op::Je,{K::Imm,2,R::None,R::None,R::None,15440},{}}, // je 0x3c50
{0x3c1a,0x3c1c,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,64}}, // mov al, 0x40
{0x3c1c,0x3c1f,Op::Mov,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,6409}}, // mov bx, 0x1909
{0x3c1f,0x3c22,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,7}}, // cmp si, 7
{0x3c22,0x3c24,Op::Je,{K::Imm,2,R::None,R::None,R::None,15440},{}}, // je 0x3c50
{0x3c24,0x3c27,Op::Mov,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,6473}}, // mov bx, 0x1949
{0x3c27,0x3c2a,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,11}}, // cmp si, 0xb
{0x3c2a,0x3c2c,Op::Je,{K::Imm,2,R::None,R::None,R::None,15440},{}}, // je 0x3c50
{0x3c2c,0x3c2e,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,8}}, // mov al, 8
{0x3c2e,0x3c31,Op::Mov,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,6425}}, // mov bx, 0x1919
{0x3c31,0x3c34,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,10}}, // cmp si, 0xa
{0x3c34,0x3c36,Op::Je,{K::Imm,2,R::None,R::None,R::None,15440},{}}, // je 0x3c50
{0x3c36,0x3c39,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,64}}, // cmp si, 0x40
{0x3c39,0x3c3b,Op::Je,{K::Imm,2,R::None,R::None,R::None,15485},{}}, // je 0x3c7d
{0x3c3b,0x3c3e,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,121}}, // cmp si, 0x79
{0x3c3e,0x3c40,Op::Jne,{K::Imm,2,R::None,R::None,R::None,15427},{}}, // jne 0x3c43
{0x3c40,0x3c43,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15552},{}}, // jmp 0x3cc0
{0x3c43,0x3c46,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,123}}, // cmp si, 0x7b
{0x3c46,0x3c48,Op::Je,{K::Imm,2,R::None,R::None,R::None,15514},{}}, // je 0x3c9a
{0x3c48,0x3c4b,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,6}}, // cmp si, 6
{0x3c4b,0x3c4d,Op::Je,{K::Imm,2,R::None,R::None,R::None,15507},{}}, // je 0x3c93
{0x3c4d,0x3c50,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // jmp 0x3bac
{0x3c50,0x3c53,Op::Mov,{K::Mem,1,R::CS,R::BX,R::DI,0},{K::Reg,1,R::CL}}, // mov byte ptr cs:[bx + di], cl
{0x3c53,0x3c55,Op::Mov,{K::Reg,2,R::BX},{K::Reg,2,R::DI}}, // mov bx, di
{0x3c55,0x3c58,Op::Mov,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,0}}, // mov si, 0
{0x3c58,0x3c5d,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5253},{K::Imm,1,R::None,R::None,R::None,0}}, // cmp byte ptr [si + 0x1485], 0
{0x3c5d,0x3c5f,Op::Je,{K::Imm,2,R::None,R::None,R::None,15476},{}}, // je 0x3c74
{0x3c5f,0x3c63,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5313},{K::Reg,1,R::BL}}, // cmp byte ptr [si + 0x14c1], bl
{0x3c63,0x3c65,Op::Jne,{K::Imm,2,R::None,R::None,R::None,15476},{}}, // jne 0x3c74
{0x3c65,0x3c69,Op::Or,{K::Mem,1,R::None,R::SI,R::None,5433},{K::Reg,1,R::AL}}, // or byte ptr [si + 0x1539], al
{0x3c69,0x3c6a,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3c6a,0x3c6b,Op::Push,{K::Reg,2,R::BX},{}}, // push bx
{0x3c6b,0x3c6c,Op::Push,{K::Reg,2,R::SI},{}}, // push si
{0x3c6c,0x3c6f,Op::Call,{K::Imm,2,R::None,R::None,R::None,12676},{}}, // call 0x3184
{0x3c6f,0x3c72,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x3c72,0x3c73,Op::Pop,{K::Reg,2,R::BX},{}}, // pop bx
{0x3c73,0x3c74,Op::Pop,{K::Reg,2,R::AX},{}}, // pop ax
{0x3c74,0x3c75,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x3c75,0x3c78,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,20}}, // cmp si, 0x14
{0x3c78,0x3c7a,Op::Jne,{K::Imm,2,R::None,R::None,R::None,15448},{}}, // jne 0x3c58
{0x3c7a,0x3c7d,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // jmp 0x3bac
{0x3c7d,0x3c81,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6505},{K::Reg,1,R::CL}}, // mov byte ptr [di + 0x1969], cl
{0x3c81,0x3c84,Op::Cmp,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,64}}, // cmp cl, 0x40
{0x3c84,0x3c86,Op::Jl,{K::Imm,2,R::None,R::None,R::None,15497},{}}, // jl 0x3c89
{0x3c86,0x3c89,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // jmp 0x3bac
{0x3c89,0x3c8a,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x3c8a,0x3c8d,Op::Call,{K::Imm,2,R::None,R::None,R::None,15134},{}}, // call 0x3b1e
{0x3c8d,0x3c90,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x3c90,0x3c93,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // jmp 0x3bac
{0x3c93,0x3c97,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6393},{K::Reg,1,R::CL}}, // mov byte ptr [di + 0x18f9], cl
{0x3c97,0x3c9a,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // jmp 0x3bac
{0x3c9a,0x3c9d,Op::Mov,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,0}}, // mov si, 0
{0x3c9d,0x3ca2,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5253},{K::Imm,1,R::None,R::None,R::None,1}}, // cmp byte ptr [si + 0x1485], 1
{0x3ca2,0x3ca4,Op::Jne,{K::Imm,2,R::None,R::None,R::None,15543},{}}, // jne 0x3cb7
{0x3ca4,0x3ca6,Op::Mov,{K::Reg,2,R::BX},{K::Reg,2,R::DI}}, // mov bx, di
{0x3ca6,0x3caa,Op::Cmp,{K::Mem,1,R::None,R::SI,R::None,5313},{K::Reg,1,R::BL}}, // cmp byte ptr [si + 0x14c1], bl
{0x3caa,0x3cac,Op::Jne,{K::Imm,2,R::None,R::None,R::None,15543},{}}, // jne 0x3cb7
{0x3cac,0x3cb0,Op::Push,{K::Mem,2,R::None,R::SI,R::None,5333},{}}, // push word ptr [si + 0x14d5]
{0x3cb0,0x3cb1,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x3cb1,0x3cb4,Op::Call,{K::Imm,2,R::None,R::None,R::None,14796},{}}, // call 0x39cc
{0x3cb4,0x3cb7,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,4}}, // add sp, 4
{0x3cb7,0x3cb8,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x3cb8,0x3cbb,Op::Cmp,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,20}}, // cmp si, 0x14
{0x3cbb,0x3cbd,Op::Jne,{K::Imm,2,R::None,R::None,R::None,15517},{}}, // jne 0x3c9d
{0x3cbd,0x3cc0,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15276},{}}, // jmp 0x3bac
{0x3cc0,0x3cc5,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6505},{K::Imm,1,R::None,R::None,R::None,0}}, // mov byte ptr [di + 0x1969], 0
{0x3cc5,0x3cc6,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x3cc6,0x3cc9,Op::Call,{K::Imm,2,R::None,R::None,R::None,15134},{}}, // call 0x3b1e
{0x3cc9,0x3ccc,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,2}}, // add sp, 2
{0x3ccc,0x3cd1,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6489},{K::Imm,1,R::None,R::None,R::None,0}}, // mov byte ptr [di + 0x1959], 0
{0x3cd1,0x3cd6,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6473},{K::Imm,1,R::None,R::None,R::None,127}}, // mov byte ptr [di + 0x1949], 0x7f
{0x3cd6,0x3cdb,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6441},{K::Imm,1,R::None,R::None,R::None,0}}, // mov byte ptr [di + 0x1929], 0
{0x3cdb,0x3ce0,Op::Mov,{K::Mem,1,R::None,R::DI,R::None,6457},{K::Imm,1,R::None,R::None,R::None,64}}, // mov byte ptr [di + 0x1939], 0x40
{0x3ce0,0x3ce2,Op::Mov,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,193}}, // mov al, 0xc1
{0x3ce2,0x3ce5,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,15443},{}}, // jmp 0x3c53
{0x3ed8,0x3ed9,Op::Push,{K::Reg,2,R::BP},{}}, // push bp
{0x3ed9,0x3edb,Op::Mov,{K::Reg,2,R::BP},{K::Reg,2,R::SP}}, // mov bp, sp
{0x3edb,0x3ede,Op::Sub,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,12}}, // sub sp, 0xc
{0x3ede,0x3ee2,Op::Mov,{K::Reg,2,R::DI},{K::Mem,2,R::None,R::None,R::None,298}}, // mov di, word ptr [0x12a]
{0x3ee2,0x3ee5,Op::Cmp,{K::Reg,2,R::DI},{K::Imm,2,R::None,R::None,R::None,0}}, // cmp di, 0
{0x3ee5,0x3ee7,Op::Je,{K::Imm,2,R::None,R::None,R::None,16159},{}}, // je 0x3f1f
{0x3ee7,0x3eea,Op::Mov,{K::Reg,2,R::SI},{K::Imm,2,R::None,R::None,R::None,880}}, // mov si, 0x370
{0x3eea,0x3eed,Op::Mov,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,0}}, // mov ax, 0
{0x3eed,0x3ef0,Op::Mov,{K::Reg,2,R::BX},{K::Imm,2,R::None,R::None,R::None,0}}, // mov bx, 0
{0x3ef0,0x3ef3,Op::Mov,{K::Reg,2,R::CX},{K::Imm,2,R::None,R::None,R::None,0}}, // mov cx, 0
{0x3ef3,0x3ef5,Op::Mov,{K::Reg,1,R::AL},{K::Mem,1,R::None,R::SI,R::None,0}}, // mov al, byte ptr [si]
{0x3ef5,0x3ef7,Op::Cmp,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,240}}, // cmp al, 0xf0
{0x3ef7,0x3ef9,Op::Je,{K::Imm,2,R::None,R::None,R::None,16169},{}}, // je 0x3f29
{0x3ef9,0x3efb,Op::Cmp,{K::Reg,1,R::AL},{K::Imm,1,R::None,R::None,R::None,247}}, // cmp al, 0xf7
{0x3efb,0x3efd,Op::Je,{K::Imm,2,R::None,R::None,R::None,16169},{}}, // je 0x3f29
{0x3efd,0x3efe,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x3efe,0x3f00,Op::Mov,{K::Reg,1,R::BL},{K::Mem,1,R::None,R::SI,R::None,0}}, // mov bl, byte ptr [si]
{0x3f00,0x3f01,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x3f01,0x3f03,Op::Mov,{K::Reg,1,R::DL},{K::Reg,1,R::AL}}, // mov dl, al
{0x3f03,0x3f06,Op::And,{K::Reg,1,R::DL},{K::Imm,1,R::None,R::None,R::None,240}}, // and dl, 0xf0
{0x3f06,0x3f09,Op::Cmp,{K::Reg,1,R::DL},{K::Imm,1,R::None,R::None,R::None,192}}, // cmp dl, 0xc0
{0x3f09,0x3f0b,Op::Je,{K::Imm,2,R::None,R::None,R::None,16147},{}}, // je 0x3f13
{0x3f0b,0x3f0e,Op::Cmp,{K::Reg,1,R::DL},{K::Imm,1,R::None,R::None,R::None,208}}, // cmp dl, 0xd0
{0x3f0e,0x3f10,Op::Je,{K::Imm,2,R::None,R::None,R::None,16147},{}}, // je 0x3f13
{0x3f10,0x3f12,Op::Mov,{K::Reg,1,R::CL},{K::Mem,1,R::None,R::SI,R::None,0}}, // mov cl, byte ptr [si]
{0x3f12,0x3f13,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x3f13,0x3f14,Op::Push,{K::Reg,2,R::CX},{}}, // push cx
{0x3f14,0x3f15,Op::Push,{K::Reg,2,R::BX},{}}, // push bx
{0x3f15,0x3f16,Op::Push,{K::Reg,2,R::AX},{}}, // push ax
{0x3f16,0x3f19,Op::Call,{K::Imm,2,R::None,R::None,R::None,15188},{}}, // call 0x3b54
{0x3f19,0x3f1c,Op::Add,{K::Reg,2,R::SP},{K::Imm,2,R::None,R::None,R::None,6}}, // add sp, 6
{0x3f1c,0x3f1d,Op::Dec,{K::Reg,2,R::DI},{}}, // dec di
{0x3f1d,0x3f1f,Op::Jne,{K::Imm,2,R::None,R::None,R::None,16106},{}}, // jne 0x3eea
{0x3f1f,0x3f25,Op::Mov,{K::Mem,2,R::None,R::None,R::None,294},{K::Imm,2,R::None,R::None,R::None,1}}, // mov word ptr [0x126], 1
{0x3f25,0x3f27,Op::Mov,{K::Reg,2,R::SP},{K::Reg,2,R::BP}}, // mov sp, bp
{0x3f27,0x3f28,Op::Pop,{K::Reg,2,R::BP},{}}, // pop bp
{0x3f28,0x3f29,Op::Ret,{},{}}, // ret 
{0x3f29,0x3f2a,Op::Push,{K::Reg,2,R::DI},{}}, // push di
{0x3f2a,0x3f2d,Op::Mov,{K::Mem,2,R::None,R::BP,R::None,-12},{K::Reg,2,R::AX}}, // mov word ptr [bp - 0xc], ax
{0x3f2d,0x3f2e,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x3f2e,0x3f31,Op::Mov,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,0}}, // mov ax, 0
{0x3f31,0x3f34,Op::Mov,{K::Reg,2,R::DX},{K::Imm,2,R::None,R::None,R::None,0}}, // mov dx, 0
{0x3f34,0x3f36,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,16191},{}}, // jmp 0x3f3f
{0x3f36,0x3f39,Op::Mov,{K::Reg,2,R::CX},{K::Imm,2,R::None,R::None,R::None,7}}, // mov cx, 7
{0x3f39,0x3f3b,Op::Shl,{K::Reg,2,R::AX},{K::Imm,2,R::None,R::None,R::None,1}}, // shl ax, 1
{0x3f3b,0x3f3d,Op::Rcl,{K::Reg,2,R::DX},{K::Imm,2,R::None,R::None,R::None,1}}, // rcl dx, 1
{0x3f3d,0x3f3f,Op::Loop,{K::Imm,2,R::None,R::None,R::None,16185},{}}, // loop 0x3f39
{0x3f3f,0x3f41,Op::Mov,{K::Reg,1,R::CL},{K::Mem,1,R::None,R::SI,R::None,0}}, // mov cl, byte ptr [si]
{0x3f41,0x3f42,Op::Inc,{K::Reg,2,R::SI},{}}, // inc si
{0x3f42,0x3f44,Op::Mov,{K::Reg,1,R::CH},{K::Reg,1,R::CL}}, // mov ch, cl
{0x3f44,0x3f47,Op::And,{K::Reg,1,R::CL},{K::Imm,1,R::None,R::None,R::None,127}}, // and cl, 0x7f
{0x3f47,0x3f49,Op::Or,{K::Reg,1,R::AL},{K::Reg,1,R::CL}}, // or al, cl
{0x3f49,0x3f4b,Op::Or,{K::Reg,1,R::CH},{K::Reg,1,R::CH}}, // or ch, ch
{0x3f4b,0x3f4d,Op::Js,{K::Imm,2,R::None,R::None,R::None,16182},{}}, // js 0x3f36
{0x3f4d,0x3f4f,Op::Mov,{K::Reg,2,R::DI},{K::Reg,2,R::SI}}, // mov di, si
{0x3f4f,0x3f51,Op::Add,{K::Reg,2,R::SI},{K::Reg,2,R::AX}}, // add si, ax
{0x3f51,0x3f52,Op::Pop,{K::Reg,2,R::DI},{}}, // pop di
{0x3f52,0x3f54,Op::Jmp,{K::Imm,2,R::None,R::None,R::None,16156},{}}, // jmp 0x3f1c
};
