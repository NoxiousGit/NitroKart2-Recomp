/* Opaque, fully mipmapped course surfaces from the original VFS.
 * The values identify the PVRTC base payload before either upload path. */
static const uint64_t ground_payloads[]={
    UINT64_C(0xb5fe9ef6d1f0dc44), /* bayouroad */
    UINT64_C(0xd13c41c8b2859245), /* beach */
    UINT64_C(0x65652a5dfba1bbdc), /* beach1 */
    UINT64_C(0x5d6c6697f3064a61), /* beach4 */
    UINT64_C(0x749d436b08d4cc2b), /* beach5 */
    UINT64_C(0x765a00a6557a1fe2), /* beach7 */
    UINT64_C(0xecd03c8a92cfdb66), /* beachroad */
    UINT64_C(0x04ab6cdde639d855), /* beachroad1 */
    UINT64_C(0xb9bfde8f0703221f), /* beachroad2 */
    UINT64_C(0x42f687b7b8b138cd), /* beachroad2_new */
    UINT64_C(0x41a0ad6b2fe86757), /* beachwoodroad */
    UINT64_C(0x88f75f8629f277af), /* castle_floor */
    UINT64_C(0x04c1f263380598a5), /* cave_ground */
    UINT64_C(0x802eda2c0b3f71fd), /* courtfloor */
    UINT64_C(0xd0bce85f87b3d902), /* hellasroad2 */
    UINT64_C(0x955205db8c733e24), /* hellasroad3 */
    UINT64_C(0x3d977d602a1fa6e4), /* lab_floor */
    UINT64_C(0x3d08cf50b6f22d83), /* lava_road */
    UINT64_C(0x2d4a4c6f0a759aa0), /* lava_soil */
    UINT64_C(0xeb0a08fe1adba4fa), /* mansion_carpet */
    UINT64_C(0xb0199b1b632f6366), /* mayaroad1 */
    UINT64_C(0xb394c81e46c01620), /* mayaroad2 */
    UINT64_C(0x374213cfc71b33e8), /* mayaroad3 */
    UINT64_C(0xd8d5091b9b2746b4), /* mountain_road */
    UINT64_C(0x7cba4a0ee20e89ce), /* night_road */
    UINT64_C(0xc145c07b744c7d89), /* plankrailroad */
    UINT64_C(0x492c4b801efc5b87), /* railsand */
    UINT64_C(0x249a6b73d61e7578), /* saloonfloor */
    UINT64_C(0x4b6d33b8b5d23be5), /* sewer_road1 */
    UINT64_C(0xe69d322b223856d4), /* snow */
    UINT64_C(0x48c57b1ac47303db), /* snow_road */
    UINT64_C(0xe8823ed0fb613779), /* space_road */
    UINT64_C(0xadb9e0d1b6c4825a), /* space_stationroad */
};

static uint64_t texture_payload_hash(const uint8_t *bytes,size_t length) {
    uint64_t hash=UINT64_C(14695981039346656037);
    for (size_t i=0;i<length;++i) hash=(hash^bytes[i])*UINT64_C(1099511628211);
    return hash;
}

static GLint texture_2d_binding(void) {
    GLint object=0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&object);
    return object;
}

static unsigned ground_slot(Context *c,GLuint object) {
    for (unsigned i=0;i<c->ground_texture_count;++i) if (c->ground_textures[i]==object) return i;
    return c->ground_texture_count;
}

static void forget_ground_texture(Context *c,GLuint object) {
    if (c->tropy_mask==object) c->tropy_mask=0;
    if (c->juiced_clock_frame==object) c->juiced_clock_frame=0;
    unsigned slot=ground_slot(c,object);
    if (slot<c->ground_texture_count)
        c->ground_textures[slot]=c->ground_textures[--c->ground_texture_count];
}

static void ground_texture_base(Context *c,GLuint object,uint64_t payload) {
    if (!object) return;
    forget_ground_texture(c,object);
    if (payload==UINT64_C(0x1e0f86e2ee0e6988)) c->tropy_mask=object;
    if (payload==UINT64_C(0x784d12c812c09f99)) c->juiced_clock_frame=object;
    if (!payload || c->ground_texture_count>=sizeof c->ground_textures/sizeof c->ground_textures[0]) return;
#ifdef NK2_FAULT_TRACE
    if (c->legacy_ground_filter) return;
#endif
    for (unsigned i=0;i<sizeof ground_payloads/sizeof ground_payloads[0];++i) {
        if (ground_payloads[i]!=payload) continue;
        c->ground_textures[c->ground_texture_count++]=object;
        GLint old=0;
        glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,&old);
        if (old==GL_LINEAR_MIPMAP_NEAREST)
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        if (c->texture_profile)
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","ground_sampler texture=%u payload=%016llx previous=%x",
                                object,(unsigned long long)payload,old);
        return;
    }
}

static uint32_t ground_texture_filter(Context *c,const uint32_t *r) {
    if (r[0]==GL_TEXTURE_2D && r[1]==GL_TEXTURE_MIN_FILTER && r[2]==GL_LINEAR_MIPMAP_NEAREST &&
        c->ground_texture_count && ground_slot(c,(GLuint)texture_2d_binding())<c->ground_texture_count)
        return GL_LINEAR_MIPMAP_LINEAR;
    return r[2];
}
