MASK = 0xFFFFFFFF
GAMMA = 0x9E3779B9
MUL = 0x9E3779B1
DOMAINS = {"INIT": 0x494E4954, "DATA": 0x44415441,
           "FINAL": 0x46494E4C, "OUT": 0x4F555450}

def rol(x, r):
    x &= MASK; r &= 31
    return ((x << r) | (x >> ((-r) & 31))) & MASK

def ror(x, r): return rol(x, -r)

def cell(a,b,c):
    u=((b^c)*MUL)&MASK; v=u^(u>>16); r,q=v&31,(v>>6)&31
    m=MASK if (v>>5)&1 else 0
    d=rol((v+c)&MASK,q)^b
    z=((a+(d&(~m&MASK)))&MASK)^(d&m)
    return rol(z,r)

def cell_inverse(y,b,c):
    u=((b^c)*MUL)&MASK; v=u^(u>>16); r,q=v&31,(v>>6)&31
    m=MASK if (v>>5)&1 else 0; d=rol((v+c)&MASK,q)^b
    return ((ror(y,r)^(d&m))-(d&(~m&MASK)))&MASK

def dimension(stage,depth,domain):
    if domain==DOMAINS["OUT"]: return stage if stage<depth else stage-depth
    return stage if stage<depth else 2*depth-1-stage

def permute(state,domain):
    return permute_prefix(state,domain,2*(len(state).bit_length()-1))

def permute_prefix(state,domain,stage_count):
    s=list(state); n=len(s); depth=n.bit_length()-1
    if stage_count < 0 or stage_count > 2*depth:
        raise ValueError("invalid reduced stage count")
    for stage in range(stage_count):
        mask=1<<dimension(stage,depth,domain)
        for i in range(n):
            if i&mask: continue
            j=i|mask; c=(domain+GAMMA*(1+n*stage+i))&MASK
            e=(domain+GAMMA*(1+n*stage+j))&MASK
            s[i]=cell(s[i],s[j],c); s[j]=cell(s[j],s[i],e)
    return s

def permute_window(state,domain,first_stage,stage_count):
    s=list(state); n=len(s); depth=n.bit_length()-1
    if first_stage<0 or stage_count<0 or first_stage+stage_count>2*depth:
        raise ValueError("invalid permutation window")
    for stage in range(first_stage,first_stage+stage_count):
        mask=1<<dimension(stage,depth,domain)
        for i in range(n):
            if i&mask: continue
            j=i|mask
            c=(domain+GAMMA*(1+n*stage+i))&MASK
            d=(domain+GAMMA*(1+n*stage+j))&MASK
            s[i]=cell(s[i],s[j],c)
            s[j]=cell(s[j],s[i],d)
    return s

def initialize(key,context_length):
    kw=len(key)//4; n=max(16,2*kw); s=[(GAMMA*(i+1))&MASK for i in range(n)]
    for i in range(kw): s[i]^=int.from_bytes(key[4*i:4*i+4],"little")
    s[-1]^=len(key); s[-2]^=context_length
    return permute(s,DOMAINS["INIT"])

def bind_context(state,context):
    s=list(state); offset=0
    while len(context)-offset>=32:
        block=context[offset:offset+32]
        for i in range(8): s[i]^=int.from_bytes(block[4*i:4*i+4],"little")
        s=permute(s,DOMAINS["DATA"]); offset+=32
    tail=context[offset:]; final=tail+b"\x80"+bytes(31-len(tail))
    for i in range(8): s[i]^=int.from_bytes(final[4*i:4*i+4],"little")
    return permute(s,DOMAINS["FINAL"])

def output_block(state,index):
    s=list(state); s[-2]^=index&MASK; s[-1]^=(index>>32)&MASK
    z=permute(s,DOMAINS["OUT"])
    return b"".join(x.to_bytes(4,"little") for x in z[:8])

def derive(key,context,output_length):
    s=bind_context(initialize(key,len(context)),context); out=bytearray(); idx=0
    while len(out)<output_length:
        out.extend(output_block(s,idx)); idx+=1
    return bytes(out[:output_length])
