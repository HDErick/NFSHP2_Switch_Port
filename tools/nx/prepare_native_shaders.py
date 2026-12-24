"""Build the fixed native shader set from the renderer's canonical GLSL.

Switch 1 uses offline uam/DKSH. Switch 2 embeds GLSL for uam2rt (a fixed set of programs
compiled once at device initialization); no graphics driver is vendored here.
"""
import argparse
from pathlib import Path
import re
import subprocess

def convert(source,fragment,frame_texture=False):
    source=re.sub(r'set=\d+,','',source)
    source=source.replace('gl_InstanceIndex','gl_InstanceID')
    if not fragment:
        source=source.replace('uint first=uint(gl_InstanceID);',
            'uint first=native.nativeShadingIndex+uint(gl_InstanceID)*6u;')
    source=source.replace('layout(push_constant)','layout(std140,binding=0)')
    if not fragment:
        # Vulkan's positive-height viewport maps clip -Y to the top. Both
        # native APIs use +Y there with OriginUpperLeft (including old deko3d
        # without YAxisPointsDown). Convert once after the final projection;
        # textures, scissor, gl_FragCoord and readbacks stay top-to-bottom.
        position='gl_Position=native.nativeTransformMode!=0 ? projected : vertexPosition;'
        if source.count(position)!=1:
            raise RuntimeError('Native vertex projection boundary changed')
        source=source.replace(position,position+'\n    gl_Position.y=-gl_Position.y;')
    if fragment:
        source=source.replace('int textureFunction; int alphaTest; float lodScale; int minification;',
            'int textureFunction; int alphaTest; float lodScale; int minification;\n'
            '    layout(offset=108) int nativeTexturing;\n'
            '    layout(offset=112) int nativeClampTopLeft;\n'
            '    layout(offset=116) int nativeShowcase;')
        names={'materialTextureFunction':'textureFunction','materialAlphaTest':'alphaTest',
            'materialMinification':'minification','materialTexturing':'nativeTexturing',
            'materialClampTopLeft':'nativeClampTopLeft','showcaseEnvironmentBlend':'nativeShowcase'}
        for name,field in names.items():
            source=re.sub(r'layout\(constant_id=\d+\) const int '+name+r'=\d+;',
                '#define '+name+' draw.'+field,source)
    if frame_texture:
        # Maxwell workaround under investigation: preserve every uint/float
        # bit in one RGBA32_UINT view, but use texture-buffer fetch instructions
        # instead of the compiler's global storage-buffer address calculations.
        if fragment:
            declaration=r'layout\(std430,binding=0\) readonly buffer GlyphSampling \{\s*vec4 bounds\[\];\s*\} glyphSampling;'
            source,count=re.subn(declaration,'layout(binding=3) uniform usamplerBuffer nativeFrameTexture;',source)
            source=source.replace('glyphSampling.bounds.length()','textureSize(nativeFrameTexture)')
            source=re.sub(r'glyphSampling\.bounds\[([^\[\]]+)\]',
                r'uintBitsToFloat(texelFetch(nativeFrameTexture,int(\1)))',source)
        else:
            declaration=r'layout\(std430,binding=0\) readonly buffer NativeFrameData \{\s*uvec4 words\[\];\s*\} frameData;'
            source,count=re.subn(declaration,'layout(binding=0) uniform usamplerBuffer nativeFrameTexture;',source)
            source=source.replace('frameData.words.length()','textureSize(nativeFrameTexture)')
            source=re.sub(r'frameData\.words\[([^\[\]]+)\]',
                r'texelFetch(nativeFrameTexture,int(\1))',source)
        if count!=1 or 'frameData.words' in source or 'glyphSampling.bounds' in source:
            raise RuntimeError('Native frame texture conversion boundary changed')
    return source

# Selection order must match NativeDkFragmentVariant. Rare modes retain the
# generic shader; these variants change constants, never source equations.
FRAGMENT_VARIANTS=[(function,alpha,1) for function in range(2) for alpha in range(3)]+[(0,alpha,0) for alpha in range(3)]

def specialize(source,function,alpha,texturing):
    for name,value in [('materialTextureFunction',function),('materialAlphaTest',alpha),
                       ('materialTexturing',texturing),('showcaseEnvironmentBlend',0)]:
        source,count=re.subn(r'^#define '+name+r' draw\.\w+$','#define '+name+' '+str(value),source,flags=re.M)
        if count!=1:raise RuntimeError('Native specialization boundary changed: '+name)
    return source

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--source',required=True)
    parser.add_argument('--output',required=True)
    parser.add_argument('--uam')
    parser.add_argument('--frame-texture',action='store_true')
    args=parser.parse_args()
    canonical=Path(args.source).read_text()
    output=Path(args.output);output.mkdir(parents=True,exist_ok=True)
    header=['// Generated native programs; compiled from the canonical shader equations.']
    sources={}
    def emit(stage,name,stem,glsl):
        path=output/(stem+'.glsl');path.write_text(glsl)
        if args.uam:
            binary=output/(stem+'.dksh')
            subprocess.run([args.uam,'-s',stage,'-o',str(binary),str(path)],check=True)
            data=binary.read_bytes()
            header.append('alignas(16) constexpr unsigned char '+name+'Program[]={'+
                ','.join(str(value) for value in data)+'};')
        else:
            header.append('constexpr char '+name+'GLSL[]=R"native('+glsl+')native";')
    for stage,name in [('vert','Vertex'),('frag','Fragment')]:
        match=re.search('vulkan'+name+r'GLSL\[\]=R"glsl\((.*?)\)glsl";',canonical,re.S)
        if not match:raise RuntimeError('Missing '+stage+' shader')
        sources[stage]=convert(match.group(1),stage=='frag',args.frame_texture)
        emit(stage,'dk'+name,'native.'+stage,sources[stage])
    for index,variant in enumerate(FRAGMENT_VARIANTS):
        emit('frag','dkFragment'+str(index),'native.frag.'+str(index),specialize(sources['frag'],*variant))
    header.append('constexpr std::size_t dkFragmentVariantCount='+str(len(FRAGMENT_VARIANTS))+';')
    if args.uam:
        header.append('struct NativeDkFragmentSource {const unsigned char* bytes;std::size_t size;};')
        header.append('constexpr NativeDkFragmentSource dkFragmentSources[]={'+','.join(
            '{dkFragment'+str(i)+'Program,sizeof(dkFragment'+str(i)+'Program)}' for i in range(len(FRAGMENT_VARIANTS)))+'};')
    else:
        header.append('constexpr const char* dkFragmentSources[]={'+','.join(
            'dkFragment'+str(i)+'GLSL' for i in range(len(FRAGMENT_VARIANTS)))+'};')
    (output/'native_dk_shaders.inc').write_text('\n'.join(header)+'\n')
if __name__=='__main__':main()
