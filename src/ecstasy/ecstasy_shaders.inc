[[maybe_unused]] constexpr char vulkanVertexGLSL[]=R"glsl(#version 450
layout(location=0) in vec4 vertexPosition;
layout(location=1) in vec3 vertexTexture;
layout(location=2) in vec4 vertexColor;
layout(location=3) in vec2 vertexLod;
layout(location=4) in uint vertexGlyphBounds;
layout(location=5) in vec3 vertexNormal;
layout(std430,set=1,binding=0) readonly buffer NativeFrameData {
    uvec4 words[];
} frameData;
// Integer metadata must remain integer through storage-buffer loads. Reinterpret
// only actual float payloads; indices/flags never pass through floating point.
bool nativeFrameRange(uint first,uint count) {
    uint total=uint(frameData.words.length());
    return first<=total && count<=total-first;
}
vec4 nativeFrameValue(uint index) { return uintBitsToFloat(frameData.words[index]); }
layout(location=0) out vec3 uvq;
layout(location=1) out vec4 color;
layout(location=2) flat out vec2 lodParameters;
layout(location=3) flat out uint glyphBoundsIndex;
// All material passes retain one invariant, explicitly ordered projection.
invariant gl_Position;
layout(push_constant) uniform NativeDrawParameters {
    layout(offset=0) int textureFunction;
    layout(offset=4) int alphaTest;
    layout(offset=8) float lodScale;
    layout(offset=12) int minification;
    layout(offset=16) mat4 nativeModelToClip;
    layout(offset=80) vec4 nativeClipMapping;
    layout(offset=96) int nativeTransformMode;
    layout(offset=100) float nativeTextureQScale;
    layout(offset=104) uint nativeShadingIndex;
} native;
// The material record keeps the exact decoded FE/IG coefficients and the
// two original 1025-sample response tables. Three padding floats align each
// table; they are never samples. Programmatic materials retain native pow.
float nativeCoefficient(uint material,uint index) {
    return nativeFrameValue(material+index/4u)[index%4u];
}
float nativeSpecularResponse(uint material,float base,bool alphaMaterial) {
    precise float limited=max(base,nativeCoefficient(material,2u));
    if(nativeFrameValue(material+4u).x!=0.0 && limited>=0.1 && limited<=1.0) {
        precise float scaled=(limited-0.1)*(1024.0/0.9);
        uint index=min(uint(scaled),1023u);
        precise float fraction=scaled-float(index);
        uint first=material+5u+(alphaMaterial ? 257u:0u);
        precise float lower=nativeFrameValue(first+index/4u)[index%4u];
        uint next=index+1u;
        precise float upper=nativeFrameValue(first+next/4u)[next%4u];
        precise float value=lower+fraction*(upper-lower);
        return value;
    }
    precise float value=nativeCoefficient(material,alphaMaterial ? 13u:1u)*
        pow(limited,nativeCoefficient(material,alphaMaterial ? 12u:0u));
    return value;
}
vec3 nativeReflection(uint shading,vec3 position,vec3 normal) {
    precise vec3 relative;
    precise float twiceDot=0.0;
    for(uint axis=0u;axis<3u;++axis) {
        relative[axis]=position[axis]-nativeFrameValue(shading+3u)[axis];
        twiceDot=twiceDot+relative[axis]*normal[axis];
        twiceDot=twiceDot+relative[axis]*normal[axis];
    }
    precise vec3 reflection;
    precise float squared=0.0;
    for(uint axis=0u;axis<3u;++axis) {
        reflection[axis]=relative[axis]-normal[axis]*twiceDot;
        squared=squared+reflection[axis]*reflection[axis];
    }
    precise float inverseLength=squared>0.0 ? 1.0/sqrt(squared):0.0;
    for(uint axis=0u;axis<3u;++axis)reflection[axis]=reflection[axis]*inverseLength;
    return reflection;
}
vec4 nativeLitColor(uint shading,uint material,uint flags,vec3 position,
    vec3 normal,vec3 authoredColor,vec3 preparedReflection,bool hasReflection) {
    bool materialAlpha=(flags&4u)!=0u;
    bool rgbSpecular=nativeCoefficient(material,8u)!=0.0 ||
        nativeCoefficient(material,9u)!=0.0 || nativeCoefficient(material,10u)!=0.0;
    bool litSpecular=(flags&128u)!=0u && (rgbSpecular ||
        (materialAlpha && nativeCoefficient(material,15u)!=0.0));
    bool alphaSpecular=(flags&64u)!=0u && nativeCoefficient(material,15u)!=0.0;
    precise vec3 reflection=vec3(0.0);
    if(litSpecular || alphaSpecular)
        reflection=hasReflection ? preparedReflection:nativeReflection(shading,position,normal);
    precise vec4 outputColor=vec4(authoredColor,1.0);
    if((flags&128u)!=0u) {
        precise vec3 diffuse=vec3(0.0);
        precise vec3 specular=vec3(0.0);
        for(uint light=0u;light<3u;++light) {
            precise float normalDot=0.0;
            for(uint axis=0u;axis<3u;++axis)
                normalDot=normalDot+nativeFrameValue(shading+4u+axis)[light]*normal[axis];
            diffuse[light]=max(normalDot,0.0);
            if(litSpecular) {
                precise float reflectionDot=0.0;
                for(uint axis=0u;axis<3u;++axis)
                    reflectionDot=reflectionDot+nativeFrameValue(shading+4u+axis)[light]*reflection[axis];
                specular[light]=nativeSpecularResponse(material,reflectionDot,materialAlpha);
            }
        }
        for(uint axis=0u;axis<4u;++axis) {
            precise float value=nativeFrameValue(shading+12u)[axis];
            for(uint light=0u;light<3u;++light)
                value=value+nativeFrameValue(shading+13u+light)[axis]*diffuse[light];
            for(uint light=0u;light<3u;++light)
                value=value+nativeFrameValue(shading+16u+light)[axis]*specular[light];
            if(axis<3u) {
                // Source 5-bit colors were divided by16 without rounding;
                // multiplying by128 recovers the exact authored integer*8.
                precise float authored=authoredColor[axis]*128.0;
                value=value*(1.0+(authored-255.0)*nativeCoefficient(material,3u));
            }
            outputColor[axis]=float(int(clamp(value,0.0,255.0)))/128.0;
        }
    }
    if((flags&64u)!=0u) {
        precise float reflectionDot=0.0;
        if(alphaSpecular)for(uint axis=0u;axis<3u;++axis)
            reflectionDot=reflectionDot+nativeFrameValue(shading+4u+axis).x*reflection[axis];
        precise float specularAlpha=alphaSpecular ? nativeSpecularResponse(material,reflectionDot,true):0.0;
        precise float alpha=nativeCoefficient(material,14u)+nativeCoefficient(material,15u)*specularAlpha;
        outputColor.a=float(int(clamp(alpha,0.0,255.0)))/128.0;
    }
    return outputColor;
}
void nativeShade(uint shading,vec3 position,vec3 normal,out vec3 shadedTexture,out vec4 shadedColor) {
    uint flags=frameData.words[shading].x;
    uint mode=frameData.words[shading].y;
    uint material=frameData.words[shading].z;
    if(((mode&1u)!=0u || (flags&192u)!=0u) && !nativeFrameRange(material,519u)) {
        shadedTexture=vertexTexture;shadedColor=vertexColor;return;
    }
    precise vec4 parameters=nativeFrameValue(shading+1u);
    precise vec3 coordinates=vec3(vertexTexture.xy+parameters.yz,vertexTexture.z);
    precise vec4 result=vec4(vertexColor.rgb,parameters.x);
    if((mode&1u)!=0u) {
        precise vec3 reflection=nativeReflection(shading,position,normal);
        precise vec3 mapped;
        for(uint axis=0u;axis<3u;++axis) {
            precise float sign=axis==1u ? 1.0:-1.0;
            mapped[axis]=(nativeFrameValue(shading+8u)[axis]*sign)*reflection.x;
            mapped[axis]=mapped[axis]+(nativeFrameValue(shading+9u)[axis]*sign)*reflection.y;
            mapped[axis]=mapped[axis]+(nativeFrameValue(shading+10u)[axis]*sign)*reflection.z;
        }
        precise float z=mapped.z+1.0;
        precise float squared=mapped.x*mapped.x+mapped.y*mapped.y;
        squared=squared+z*z;
        precise float sphereInverse=squared>0.0 ? 1.0/sqrt(squared):0.0;
        coordinates=vec3(0.5+(mapped.x*sphereInverse)*0.5,0.5+(mapped.y*sphereInverse)*0.5,1.0);
        result=vec4(1.0);
        if((flags&4u)!=0u) {
            if((flags&128u)!=0u)
                result=nativeLitColor(shading,material,flags,position,normal,vertexColor.rgb,reflection,true);
            else result=vec4(vertexColor.rgb,1.0);
        }
        precise float alpha=nativeCoefficient(material,7u)+nativeCoefficient(material,11u)*mapped.z;
        // convertFloatToInt32 saturates at the signed bounds before the
        // released low-byte wrap. Preserve that operation without clamping
        // material alpha to an invented transparency range.
        int integerAlpha=alpha>=2147483648.0 ? 2147483647:
            alpha< -2147483648.0 ? (-2147483647-1):int(alpha);
        result.a=float(uint(integerAlpha)&255u)/128.0;
        if((mode&2u)!=0u)result.a=result.a*(128.0/255.0);
    } else if((flags&192u)!=0u) {
        result=nativeLitColor(shading,material,flags,position,normal,vertexColor.rgb,vec3(0.0),false);
        result.a=result.a*parameters.x;
    }
    shadedTexture=coordinates;shadedColor=result;
}
void main() {
    mat4 modelToClip=native.nativeModelToClip;
    vec4 clipMapping=native.nativeClipMapping;
    float textureQScale=native.nativeTextureQScale;
    uint shading=native.nativeShadingIndex;
    if(native.nativeTransformMode==2) {
        // FirstInstance selects the immutable transform AND shading inputs;
        // no resident vertex is rewritten with a frame-local table offset.
        uint first=uint(gl_InstanceIndex);
        if(!nativeFrameRange(first,6u)) {
            gl_Position=vec4(2.0,2.0,2.0,1.0);uvq=vec3(0.0);color=vec4(0.0);
            lodParameters=vec2(0.0);glyphBoundsIndex=0u;return;
        }
        modelToClip=mat4(nativeFrameValue(first),nativeFrameValue(first+1u),
            nativeFrameValue(first+2u),nativeFrameValue(first+3u));
        clipMapping=nativeFrameValue(first+4u);
        textureQScale=nativeFrameValue(first+5u).x;
        shading=frameData.words[first+5u].y;
    }
    if(shading!=0u && !nativeFrameRange(shading,19u))shading=0u;
    precise vec4 localPosition=vertexPosition;
    if(shading!=0u) {
        localPosition.xyz=vertexPosition.xyz+nativeFrameValue(shading+2u).xyz;
        localPosition.w=nativeFrameValue(shading+2u).w;
    }
    precise vec4 projected=modelToClip[0]*localPosition.x;
    projected=projected+modelToClip[1]*localPosition.y;
    projected=projected+modelToClip[2]*localPosition.z;
    projected=projected+modelToClip[3]*localPosition.w;
    projected.z=(projected.z+projected.w)*0.5;
    projected.xy=projected.xy*clipMapping.xy+projected.w*clipMapping.zw;
    gl_Position=native.nativeTransformMode!=0 ? projected : vertexPosition;
    uvq=vertexTexture;color=vertexColor;
    if(shading!=0u)nativeShade(shading,vertexPosition.xyz,vertexNormal,uvq,color);
    lodParameters=vec2(native.nativeTransformMode!=0 ? textureQScale : vertexLod.x,vertexLod.y);
    glyphBoundsIndex=native.nativeTransformMode==2 ? 0u:vertexGlyphBounds;
}
)glsl";

[[maybe_unused]] constexpr char vulkanFragmentGLSL[]=R"glsl(#version 450
layout(set=0,binding=0) uniform sampler2D imageTexture;
layout(set=0,binding=1) uniform sampler2D magnifiedTexture;
layout(set=0,binding=2) uniform sampler2D uiTexture;
layout(std430,set=1,binding=0) readonly buffer GlyphSampling {
    vec4 bounds[];
} glyphSampling;
layout(location=0) in vec3 uvq;
layout(location=1) in vec4 color;
layout(location=2) flat in vec2 lodParameters;
layout(location=3) flat in uint glyphBoundsIndex;
layout(location=0) out vec4 fragmentColor;
layout(push_constant) uniform DrawParameters {
    int textureFunction; int alphaTest; float lodScale; int minification;
} draw;
// These three values are already immutable for each native draw batch.
// Specializing the existing shader by that exact state lets the Vulkan
// compiler remove unrelated fog/focus/FXAA and alpha-test paths. Source
// equations and samples are unchanged; the fog table offset stays dynamic.
layout(constant_id=0) const int materialTextureFunction=0;
layout(constant_id=1) const int materialAlphaTest=0;
layout(constant_id=2) const int materialMinification=0;
layout(constant_id=3) const int materialTexturing=1;
layout(constant_id=4) const int materialClampTopLeft=0;
// Only the Select Car body env-map path uses this native Vulkan variant.
// It translates the retail GS RGBA/128 modulation and ALPHA_2 0x48 into
// premultiplied RGB followed by hardware ONE+ONE, without saturated
// Vulkan SRC_ALPHA. No console registers are interpreted at runtime.
layout(constant_id=5) const int showcaseEnvironmentBlend=0;
// PC final-image FXAA. Edge direction is estimated from diagonal luma;
// two edge-aligned spans select a bounded blend without touching scene Z,
// original motion-blur history, source material alpha or game effects.
vec4 filterFxaa(vec2 uv) {
    vec2 pixel=1.0/vec2(textureSize(uiTexture,0));
    vec4 center=textureLod(uiTexture,uv,0.0);
    const vec3 luma=vec3(0.299,0.587,0.114);
    float middle=dot(center.rgb,luma);
    float nw=dot(textureLod(uiTexture,uv+vec2(-1.0,-1.0)*pixel,0.0).rgb,luma);
    float ne=dot(textureLod(uiTexture,uv+vec2(1.0,-1.0)*pixel,0.0).rgb,luma);
    float sw=dot(textureLod(uiTexture,uv+vec2(-1.0,1.0)*pixel,0.0).rgb,luma);
    float se=dot(textureLod(uiTexture,uv+vec2(1.0,1.0)*pixel,0.0).rgb,luma);
    float low=min(middle,min(min(nw,ne),min(sw,se)));
    float high=max(middle,max(max(nw,ne),max(sw,se)));
    if(high-low<max(0.03125,high*0.125))return center;
    vec2 direction=vec2(sw+se-nw-ne,nw+sw-ne-se);
    float reduction=max((nw+ne+sw+se)*(0.25/8.0),1.0/128.0);
    direction=clamp(direction/(min(abs(direction.x),abs(direction.y))+reduction),vec2(-8.0),vec2(8.0))*pixel;
    vec3 narrow=0.5*(textureLod(uiTexture,uv-direction/6.0,0.0).rgb+
        textureLod(uiTexture,uv+direction/6.0,0.0).rgb);
    vec3 wide=narrow*0.5+0.25*(textureLod(uiTexture,uv-direction*0.5,0.0).rgb+
        textureLod(uiTexture,uv+direction*0.5,0.0).rgb);
    float candidate=dot(wide,luma);
    return vec4(candidate<low || candidate>high ? narrow:wide,center.a);
}
void main() {
    if(materialTextureFunction==9) {
        // Native replacement of PAL11A9F0's framebuffer/CLUT operation.
        // The original selects G. Preserve all8 bits on PC rather than
        // reproducing the unrelated display-buffer alpha-LSB artifact.
        float green=texelFetch(uiTexture,ivec2(gl_FragCoord.xy),0).g;
        fragmentColor=vec4(green,green,green,1.0);
        return;
    }
    if(materialTextureFunction==10) {
        // DisplayFilter's TFX0 source is the real FilterGrey image modulated
        // by the authored RGBA/128. Quantize Cs before the ALPHA equation;
        // FIX255/128 must stay above1 and never enter a clamped blendconstant.
        vec2 uv=uvq.xy/uvq.z;
        float lod=-log2(abs(uvq.z))*lodParameters.x+lodParameters.y;
        vec4 texel=materialMinification==-2 ? textureGrad(imageTexture,uv,dFdx(uv),dFdy(uv)):
            lod<=0.0 ? textureLod(magnifiedTexture,uv,0.0):
            textureLod(imageTexture,uv,materialMinification<2 ? 0.0:lod);
        vec3 source=floor(clamp((texel.rgb*255.0)*color.rgb,0.0,255.0));
        vec3 destination=round(texelFetch(uiTexture,ivec2(gl_FragCoord.xy),0).rgb*255.0);
        // Byte-domain numerator is integral and exact in float32. Divide
        // after subtraction so negative terms round as the source7-bit shift.
        vec3 result=floor((destination*128.0+(destination-source)*(draw.lodScale*128.0))/128.0);
        fragmentColor=vec4(clamp(result,0.0,255.0)/255.0,texel.a*color.a*(255.0/128.0));
        return;
    }
    if(materialTextureFunction==5 || materialTextureFunction==6) {
        // PAL reinterprets the Z24 buffer through Z16 copies; PSMT8H
        // reads source bits8..15 after that conversion, not bits16..23.
        // The final copy is Z-tested at65535 against the original Z24
        // buffer. Nearer pixels retain the preceding alpha255 clear.
        // The CLUT permutation is inverted when its values are uploaded.
        float depth=texelFetch(imageTexture,ivec2(gl_FragCoord.xy),0).r;
        uint sourceDepth=uint(round(clamp(1.0-depth,0.0,1.0)*draw.lodScale));
        fragmentColor=glyphSampling.bounds[uint(draw.minification)+min(sourceDepth>>8u,255u)];
        return;
    }
    if(materialTextureFunction==7 || materialTextureFunction==8) {
        // PAL119F70's two-tap half-size image and final bilinear composite.
        // Source FBA sets bit7 of alpha. Native color attachments express
        // GS alpha128 as1; RGB still uses the actual source ALPHA equation.
        fragmentColor=vec4(textureLod(uiTexture,uvq.xy/uvq.z,0.0).rgb,1.0);
        return;
    }
    // The released TEX1 has LCM0. Its LOD is based on authored projected
    // Q and per-strip K, not Vulkan's screen-space UV derivatives. Two
    // samplers preserve MMAG for LOD<=0 and the independent MMIN filter.
    float q=lodParameters.x==0.0 ? uvq.z:gl_FragCoord.w*lodParameters.x;
    float lod=-log2(abs(q))*draw.lodScale+lodParameters.y;
    vec2 uv=uvq.xy/uvq.z;
    // Authored glyph coordinates include the original GS raster endpoint.
    // Native filtering at a higher-resolution pixel center must not sample
    // the adjacent atlas cell, even for a completely transparent space.
    // Only original font producers supply bounds; world/bitmap UVs are intact.
    if(glyphBoundsIndex!=0u && glyphBoundsIndex<uint(glyphSampling.bounds.length())) {
        vec4 rectangle=glyphSampling.bounds[glyphBoundsIndex];
        uv=clamp(uv,rectangle.xy,rectangle.zw);
    }
    if(materialClampTopLeft!=0) {
        // eClampTopLeft's REGION_CLAMP bounds are texels[0,1] on both axes.
        vec2 extent=vec2(textureSize(imageTexture,0));
        uv=clamp(uv,vec2(0.5)/extent,vec2(1.5)/extent);
    }
    if(materialTextureFunction==4){fragmentColor=filterFxaa(uv);return;}
    vec4 sampleColor;
    if(materialMinification==-1)sampleColor=textureLod(uiTexture,uv,0.0);
    else if(materialMinification==-2)sampleColor=textureGrad(imageTexture,uv,dFdx(uv),dFdy(uv));
    else sampleColor=lod<=0.0 ? textureLod(magnifiedTexture,uv,0.0):
        textureLod(imageTexture,uv,materialMinification<2 ? 0.0:lod);
    sampleColor.a*=255.0/128.0;
    vec4 result;
    if(materialTexturing==0)result=vec4(color.rgb*(128.0/255.0),color.a);
    else if(materialTextureFunction==0) result=sampleColor*color;
    else if(materialTextureFunction==1) result=sampleColor;
    else if(materialTextureFunction==2) result=vec4(sampleColor.rgb*color.rgb+color.a,sampleColor.a+color.a);
    else result=vec4(sampleColor.rgb*color.rgb+color.a,sampleColor.a);
    if(materialAlphaTest==1 && result.a==0.0) discard;
    // GS TFX uses (A*B)>>7 and clamps to an8-bit result before TEST.
    // Compare that integer alpha; UNORM conversion can round exact48 slightly up.
    if(materialAlphaTest==2 && floor(clamp(result.a*128.0,0.0,255.0))<=48.0) discard;
    if(showcaseEnvironmentBlend!=0) {
        // PS2 GS TEX0_2 TCC1/TFX0 produces8-bit Cs,As before ALPHA_2.
        vec3 source=floor(clamp(result.rgb*255.0,vec3(0.0),vec3(255.0)))/255.0;
        float sourceAlpha=floor(clamp(result.a*128.0,0.0,255.0))/128.0;
        result.rgb=source*sourceAlpha;
    }
    fragmentColor=result;
}
)glsl";
