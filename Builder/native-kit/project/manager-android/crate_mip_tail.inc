typedef struct {
    uint64_t base_hash;
    uint8_t last_texel[4];
} Nk2CrateMipTail;

// These original PVRs store 10924 bytes but advertise 10922. Fuse allocates
// and reads the advertised length, then submits four bytes at offset 10920.
// Preserve the original final blue and alpha channels without extending the
// guest read or changing any of the six larger levels.
static const Nk2CrateMipTail crate_mip_tails[]={
    {UINT64_C(0x8223a703f7403ece),{191,81,0,254}}, /* crate_pickup */
    {UINT64_C(0x04c6463b409121ed),{192,82,0,254}}, /* crate_wumpa */
    {UINT64_C(0xf7735183ec2da4df),{198,27,0,254}}, /* TNT */
    {UINT64_C(0x1e0b1e47fcd72444),{78,124,9,254}}, /* Nitro */
};

static void forget_crate_texture(Context *c,GLuint name) {
    for (unsigned i=0;i<sizeof crate_mip_tails/sizeof *crate_mip_tails;++i)
        if (c->crate_textures[i]==name) c->crate_textures[i]=0;
}

static const uint8_t *crate_mip_tail(Context *c,GLuint name,const uint8_t *pixels,size_t bytes,unsigned level,
                                   unsigned width,unsigned height,GLenum format,GLenum type) {
    if (!name) return pixels;
    if (!level) forget_crate_texture(c,name);
    if (!pixels || format!=GL_RGBA || type!=GL_UNSIGNED_BYTE) return pixels;
    if (!level && width==64 && height==32 && bytes==64*32*4) {
        uint64_t hash=texture_payload_hash(pixels,bytes);
        for (unsigned i=0;i<sizeof crate_mip_tails/sizeof *crate_mip_tails;++i)
            if (crate_mip_tails[i].base_hash==hash) c->crate_textures[i]=name;
    }
    if (level==6 && width==1 && height==1 && bytes==4) {
        for (unsigned i=0;i<sizeof crate_mip_tails/sizeof *crate_mip_tails;++i) {
            const uint8_t *source=crate_mip_tails[i].last_texel;
            if (c->crate_textures[i]==name && pixels[0]==source[0] && pixels[1]==source[1])
                return source;
        }
    }
    return pixels;
}
