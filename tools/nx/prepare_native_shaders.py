"""Build the fixed native shader pair from the renderer's canonical GLSL.

Switch 1 uses offline uam/DKSH. Switch 2 embeds GLSL for uam2rt (two programs
compiled once at device initialization); no graphics driver is vendored here.
"""
import argparse
from pathlib import Path
import re
import subprocess

def convert(source,fragment):
    source=re.sub(r'set=\d+,','',source)
    source=source.replace('gl_InstanceIndex','gl_InstanceID')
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
    return source

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--source',required=True)
    parser.add_argument('--output',required=True)
    parser.add_argument('--uam')
    args=parser.parse_args()
    canonical=Path(args.source).read_text()
    output=Path(args.output);output.mkdir(parents=True,exist_ok=True)
    header=['// Generated native programs; compiled from the canonical shader equations.']
    for stage,name in [('vert','Vertex'),('frag','Fragment')]:
        match=re.search('vulkan'+name+r'GLSL\[\]=R"glsl\((.*?)\)glsl";',canonical,re.S)
        if not match:raise RuntimeError('Missing '+stage+' shader')
        glsl=convert(match.group(1),stage=='frag')
        path=output/('native.'+stage+'.glsl');path.write_text(glsl)
        if args.uam:
            binary=output/('native.'+stage+'.dksh')
            subprocess.run([args.uam,'-s',stage,'-o',str(binary),str(path)],check=True)
            data=binary.read_bytes()
            header.append('alignas(16) constexpr unsigned char dk'+name+'Program[]={'+
                ','.join(str(value) for value in data)+'};')
        else:
            header.append('constexpr char dk'+name+'GLSL[]=R"native('+glsl+')native";')
    (output/'native_dk_shaders.inc').write_text('\n'.join(header)+'\n')
if __name__=='__main__':main()
