"""Check native shader adaptation without requiring a console SDK."""
from pathlib import Path
import re
import runpy
import subprocess
import sys
import tempfile

root=Path(__file__).resolve().parents[2]
generator=root/'tools/nx/prepare_native_shaders.py'
functions=runpy.run_path(str(generator))
canonical=(root/'src/ecstasy/ecstasy_shaders.inc').read_text()
sources={}
texture_sources={}
for stage,name in [('vert','Vertex'),('frag','Fragment')]:
    source=re.search('vulkan'+name+r'GLSL\[\]=R"glsl\((.*?)\)glsl";',canonical,re.S).group(1)
    sources[stage]=functions['convert'](source,stage=='frag')
    texture_sources[stage]=functions['convert'](source,stage=='frag',True)
    assert not re.search(r'\bset\s*=|push_constant|constant_id|gl_InstanceIndex',sources[stage])
    textured=texture_sources[stage]
    assert 'readonly buffer' not in textured
    assert 'frameData.words' not in textured and 'glyphSampling.bounds' not in textured
    assert f'layout(binding={3 if stage=="frag" else 0}) uniform usamplerBuffer nativeFrameTexture;' in textured
    assert 'textureSize(nativeFrameTexture)' in textured
    # Every table read retains its exact index expression and bit type. In
    # particular, integer metadata must never be numerically converted to float.
    pattern=r'glyphSampling\.bounds\[([^\[\]]+)\]' if stage=='frag' else r'frameData\.words\[([^\[\]]+)\]'
    for index in re.findall(pattern,sources[stage]):
        read=f'texelFetch(nativeFrameTexture,int({index}))'
        assert ('uintBitsToFloat('+read+')' if stage=='frag' else read) in textured
    assert textured.count('gl_Position.y=-gl_Position.y;')==(0 if stage=='frag' else 1)
assert sources['vert'].count('gl_Position.y=-gl_Position.y;')==1
assert 'uint first=native.nativeShadingIndex+uint(gl_InstanceID)*6u;' in sources['vert']
for offset in [108,112,116]:assert f'offset={offset}' in sources['frag']
variants=functions['FRAGMENT_VARIANTS']
assert variants==[(f,a,1) for f in range(2) for a in range(3)]+[(0,a,0) for a in range(3)]
specialized_names={'materialTextureFunction','materialAlphaTest','materialTexturing','showcaseEnvironmentBlend'}
for variant in variants:
    actual=functions['specialize'](sources['frag'],*variant)
    original_lines=sources['frag'].splitlines()
    specialized_lines=actual.splitlines()
    assert len(original_lines)==len(specialized_lines)
    changed=set()
    for before,after in zip(original_lines,specialized_lines):
        if before==after:continue
        name=before.split()[1]
        assert name in specialized_names and after.startswith('#define '+name+' ')
        changed.add(name)
    assert changed==specialized_names
with tempfile.TemporaryDirectory() as folder:
    subprocess.run([sys.executable,str(generator),'--source',str(root/'src/ecstasy/ecstasy_shaders.inc'),
                    '--output',folder],check=True)
    output=Path(folder)
    assert len(list(output.glob('*.glsl')))==11
    header=(output/'native_dk_shaders.inc').read_text()
    assert 'dkFragmentVariantCount=9;' in header
    assert (output/'native.vert.glsl').read_text()==sources['vert']
    assert (output/'native.frag.glsl').read_text()==sources['frag']
    for i,variant in enumerate(variants):
        assert (output/f'native.frag.{i}.glsl').read_text()==functions['specialize'](sources['frag'],*variant)
    subprocess.run([sys.executable,str(generator),'--source',str(root/'src/ecstasy/ecstasy_shaders.inc'),
                    '--output',folder,'--frame-texture'],check=True)
    assert (output/'native.vert.glsl').read_text()==texture_sources['vert']
    assert (output/'native.frag.glsl').read_text()==texture_sources['frag']
    for i,variant in enumerate(variants):
        assert (output/f'native.frag.{i}.glsl').read_text()==functions['specialize'](texture_sources['frag'],*variant)
print('Native shader orientation, ABI, storage/texture table access, variant equations and generation passed')
