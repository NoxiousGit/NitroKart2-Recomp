/* The clock effects draw textured planes. Fill the widescreen framebuffer
 * outside the clipped silhouette of the mask with its dark border texel. */
typedef struct { GLfloat x,y,z,w; } ClockPoint;
typedef struct { ClockPoint points[16]; unsigned count; } ClockPolygon;

static GLfloat clock_distance(ClockPoint p,ClockPoint plane) {
    return p.x*plane.x+p.y*plane.y+p.z*plane.z+p.w*plane.w;
}

static ClockPolygon clock_clip(const ClockPolygon *input,ClockPoint plane) {
    ClockPolygon clipped={0};
    if (!input->count) return clipped;
    ClockPoint a=input->points[input->count-1];
    GLfloat da=clock_distance(a,plane);
    for (unsigned i=0;i<input->count;++i) {
        ClockPoint b=input->points[i];
        GLfloat db=clock_distance(b,plane);
        if ((da<0 && db>0) || (da>0 && db<0)) {
            GLfloat t=da/(da-db);
            clipped.points[clipped.count++]=(ClockPoint){
                a.x+t*(b.x-a.x),a.y+t*(b.y-a.y),a.z+t*(b.z-a.z),a.w+t*(b.w-a.w)
            };
        }
        if (db>=0) clipped.points[clipped.count++]=b;
        a=b;
        da=db;
    }
    return clipped;
}

static ClockPoint clock_transform(const GLfloat m[16],ClockPoint p) {
    return (ClockPoint){
        m[0]*p.x+m[4]*p.y+m[8]*p.z+m[12]*p.w,
        m[1]*p.x+m[5]*p.y+m[9]*p.z+m[13]*p.w,
        m[2]*p.x+m[6]*p.y+m[10]*p.z+m[14]*p.w,
        m[3]*p.x+m[7]*p.y+m[11]*p.z+m[15]*p.w
    };
}

static void clock_border_draw(const ClockPolygon *polygon,GLfloat corner_uv) {
    if (polygon->count<3) return;
    GLfloat vertices[16][2],uv[16][2];
    for (unsigned i=0;i<polygon->count;++i) {
        vertices[i][0]=polygon->points[i].x;
        vertices[i][1]=polygon->points[i].y;
        uv[i][0]=uv[i][1]=corner_uv;
    }
    glVertexPointer(2,GL_FLOAT,0,vertices);
    glTexCoordPointer(2,GL_FLOAT,0,uv);
    glDrawArrays(GL_TRIANGLE_FAN,0,(GLsizei)polygon->count);
}

static bool clock_plane_matches(Context *c,const uint32_t *r,const uint8_t *indices,
                                const GLfixed corners[4][3],unsigned axis,GLuint texture) {
    if (!texture || !indices || r[0]!=GL_TRIANGLES || r[1]!=12 ||
        !c->arrays[2].enabled || c->arrays[1].enabled ||
        c->arrays[3].enabled || c->arrays[10].enabled ||
        c->arrays[0].type!=GL_FIXED || c->arrays[0].components!=3 ||
        c->arrays[2].type!=GL_FIXED || c->arrays[2].components!=2) return false;
    unsigned found=0;
    unsigned index_size=r[2]==GL_UNSIGNED_BYTE ? 1 : 2;
    for (unsigned i=0;i<12;++i) {
        unsigned index=indices[index_size*i];
        if (index_size==2) index|=(unsigned)indices[index_size*i+1]<<8;
        const uint8_t *vertex=c->arrays[0].source+index*c->arrays[0].stride;
        if ((GLfixed)nk2_read_le32(vertex+4*axis)!=corners[0][axis]) return false;
        for (unsigned j=0;j<4;++j) {
            if ((GLfixed)nk2_read_le32(vertex)==corners[j][0] &&
                (GLfixed)nk2_read_le32(vertex+4)==corners[j][1] &&
                (GLfixed)nk2_read_le32(vertex+8)==corners[j][2]) found|=1u<<j;
        }
    }
    if (found!=15 || !glIsEnabled(GL_BLEND)) return false;
    GLint unit=GL_TEXTURE0;
    glGetIntegerv(GL_ACTIVE_TEXTURE,&unit);
    glActiveTexture(GL_TEXTURE0);
    bool matched=texture_2d_binding()==(GLint)texture && glIsEnabled(GL_TEXTURE_2D);
    glActiveTexture(unit);
    return matched;
}

static void restore_clock_arrays(Context *c) {
    glVertexPointer(3,GL_FIXED,c->arrays[0].input_stride,c->arrays[0].source);
    glTexCoordPointer(2,GL_FIXED,c->arrays[2].input_stride,c->arrays[2].source);
    glClientActiveTexture(GL_TEXTURE0+c->client_unit);
}

static bool draw_wide_juiced_clock(Context *c,const uint32_t *r,const uint8_t *indices) {
    static const GLfixed corners[4][3]={
        {328489,328489,127959}, {-328489,328489,127959},
        {-328489,-328489,127959}, {328489,-328489,127959}
    };
    if (c->wide.extent<=480 || !clock_plane_matches(c,r,indices,corners,2,c->juiced_clock_frame)) return false;
#ifdef NK2_FAULT_TRACE
    if (c->legacy_clock_mask) return false;
    const unsigned sample=c->clock_mask_samples++;
    if (sample<2 || sample==10 || sample==28 || sample==52)
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","clock_mask frame=%u extent=%d expanded=1 juiced=1",
                            c->frame,c->wide.extent);
#endif
    // The frame's PVRTC alpha matte begins inside the two transparent side
    // margins. Extend from texel centers inside that matte, keeping the
    // original UV-to-position correspondence across the dial.
    const GLfixed inner=23*128+64,outer=(512-24)*128+64;
    const GLfixed amplitude=corners[0][0],z=corners[0][2];
    const GLfixed x[]={-4*amplitude,amplitude*(int64_t)(inner-32768)/32768,
                       amplitude*(int64_t)(outer-32768)/32768,4*amplitude};
    glClientActiveTexture(GL_TEXTURE0);
    for (unsigned i=0;i<3;++i) {
        const GLfixed positions[4][3]={
            {x[i],-amplitude,z},{x[i],amplitude,z},{x[i+1],-amplitude,z},{x[i+1],amplitude,z}
        };
        const GLfixed left=i==2 ? outer : inner,right=i==0 ? inner : outer;
        const GLfixed uv[4][2]={{left,0},{left,65536},{right,0},{right,65536}};
        glVertexPointer(3,GL_FIXED,0,positions);
        glTexCoordPointer(2,GL_FIXED,0,uv);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    }
    restore_clock_arrays(c);
    return true;
}

static void extend_clock_mask(Context *c,const uint32_t *r,const uint8_t *indices) {
    static const GLfixed corners[4][3]={
        {991,260084,-462059}, {-463563,260084,2494},
        {991,260084,467048}, {465545,260084,2494}
    };
    if (!clock_plane_matches(c,r,indices,corners,1,c->tropy_mask)) return;
#ifdef NK2_FAULT_TRACE
    const unsigned sample=c->clock_mask_samples++;
    if (sample<2 || sample==10 || sample==28 || sample==52) {
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","clock_mask frame=%u extent=%d expanded=%d juiced=0",
                            c->frame,c->wide.extent,!c->legacy_clock_mask && c->wide.extent>480);
        if (sample>0 && nk2_raster_scale(c->display)==1) c->clock_mask_pending=1;
    }
    if (c->legacy_clock_mask) return;
    if (c->wide.extent>480 && sample==28 && nk2_raster_scale(c->display)==1 &&
        !nk2_save_fault_frame(c->display,c->frame,88)) return;
#endif
    if (c->wide.extent<=480) return;

    const int scale=nk2_raster_scale(c->display);
    const int width=320*scale,height=c->wide.extent*scale;
    const GLfloat corner_uv=1.5f/256;
    GLint viewport[4],matrix_mode=GL_MODELVIEW;
    GLfloat projection[16],modelview[16];
    glGetIntegerv(GL_VIEWPORT,viewport);
    glGetIntegerv(GL_MATRIX_MODE,&matrix_mode);
    glGetFloatv(GL_PROJECTION_MATRIX,projection);
    glGetFloatv(GL_MODELVIEW_MATRIX,modelview);
    const GLboolean scissor=glIsEnabled(GL_SCISSOR_TEST),culling=glIsEnabled(GL_CULL_FACE);
    const GLboolean depth=glIsEnabled(GL_DEPTH_TEST);
    GLint bounds[4]={0,0,width,height};
    if (scissor) glGetIntegerv(GL_SCISSOR_BOX,bounds);

    ClockPolygon silhouette={.count=4};
    for (unsigned i=0;i<4;++i) {
        ClockPoint local={corners[i][0]/65536.f,corners[i][1]/65536.f,corners[i][2]/65536.f,1};
        ClockPoint p=clock_transform(projection,clock_transform(modelview,local));
        p.x=(viewport[2]*p.x+(2.f*viewport[0]+viewport[2]-width)*p.w)/width;
        p.y=(viewport[3]*p.y+(2.f*viewport[1]+viewport[3]-height)*p.w)/height;
        silhouette.points[i]=p;
    }
    const GLfloat left=2.f*bounds[0]/width-1,right=2.f*(bounds[0]+bounds[2])/width-1;
    const GLfloat bottom=2.f*bounds[1]/height-1,top=2.f*(bounds[1]+bounds[3])/height-1;
    const ClockPoint planes[]={
        {0,0,1,1},{0,0,-1,1},{1,0,0,-left},{-1,0,0,right},{0,1,0,-bottom},{0,-1,0,top}
    };
    for (unsigned i=0;i<sizeof planes/sizeof *planes;++i) silhouette=clock_clip(&silhouette,planes[i]);
    GLfloat winding=0;
    for (unsigned i=0;i<silhouette.count;++i) {
        ClockPoint *p=&silhouette.points[i];
        if (p->w<=0.00001f) { silhouette.count=0; break; }
        p->x/=p->w;
        p->y/=p->w;
    }
    for (unsigned i=0;i<silhouette.count;++i) {
        ClockPoint a=silhouette.points[i],b=silhouette.points[(i+1)%silhouette.count];
        winding+=a.x*b.y-b.x*a.y;
    }

    glViewport(0,0,width,height);
    if (scissor) glDisable(GL_SCISSOR_TEST);
    if (culling) glDisable(GL_CULL_FACE);
    if (depth) glDisable(GL_DEPTH_TEST);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glClientActiveTexture(GL_TEXTURE0);

    ClockPolygon remaining={.points={{-1,-1,0,1},{1,-1,0,1},{1,1,0,1},{-1,1,0,1}},.count=4};
    if (silhouette.count<3 || (winding>-0.00001f && winding<0.00001f)) {
        clock_border_draw(&remaining,corner_uv);
    } else {
        const GLfloat direction=winding>0 ? 1 : -1;
        for (unsigned i=0;i<silhouette.count && remaining.count>=3;++i) {
            ClockPoint a=silhouette.points[i],b=silhouette.points[(i+1)%silhouette.count];
            ClockPoint plane={direction*(a.y-b.y),direction*(b.x-a.x),0,0};
            if (plane.x==0 && plane.y==0) continue;
            plane.w=-plane.x*a.x-plane.y*a.y;
            const ClockPolygon outside=clock_clip(&remaining,(ClockPoint){-plane.x,-plane.y,0,-plane.w});
            clock_border_draw(&outside,corner_uv);
            remaining=clock_clip(&remaining,plane);
        }
    }

    restore_clock_arrays(c);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(matrix_mode);
    if (depth) glEnable(GL_DEPTH_TEST);
    if (culling) glEnable(GL_CULL_FACE);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
#ifdef NK2_FAULT_TRACE
    if (sample==28 && nk2_raster_scale(c->display)==1 && nk2_save_fault_frame(c->display,c->frame,89))
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","clock_mask_pair frame=%u extent=%d",c->frame,c->wide.extent);
#endif
}
