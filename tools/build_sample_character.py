"""Generate the repository-owned articulated glTF sample, with idle/walk/run clips."""
import argparse,json,math,struct
from pathlib import Path

def build(output):
    binary=bytearray();views=[];accessors=[]
    def accessor(values,fmt,kind,component,minimum=None,maximum=None):
        while len(binary)%4:binary.append(0)
        start=len(binary)
        for row in values:binary.extend(struct.pack('<'+fmt,*row))
        view=len(views);views.append(dict(buffer=0,byteOffset=start,byteLength=len(binary)-start))
        item=dict(bufferView=view,componentType=component,count=len(values),type=kind)
        if minimum is not None:item.update(min=minimum,max=maximum)
        accessors.append(item);return len(accessors)-1
    joints=[(0,1.1,0),(-.2,.85,0),(.2,.85,0),(-.46,1.5,0),(.46,1.5,0)]
    parts=[((0,1.25,0),(.3,.35,.18),0,(.13,.42,.8,1)),((0,1.78,0),(.24,.23,.22),0,(.85,.7,.3,1)),((-.2,.475,0),(.13,.375,.13),1,(.2,.25,.4,1)),((.2,.475,0),(.13,.375,.13),2,(.2,.25,.4,1)),((-.46,1.17,0),(.11,.33,.11),3,(.15,.45,.75,1)),((.46,1.17,0),(.11,.33,.11),4,(.15,.45,.75,1))]
    primitives=[];materials=[]
    parts.extend([((-.08,1.82,.21),(.025,.035,.02),0,(.015,.02,.03,1)),((.08,1.82,.21),(.025,.035,.02),0,(.015,.02,.03,1)),((0,1.7,.21),(.065,.01,.012),0,(.015,.02,.03,1))])
    for part,(center,half,joint,color) in enumerate(parts):
        positions=[];normals=[];uvs=[];indices=[]
        for axis,sign,u,v in ((0,1,1,2),(0,-1,2,1),(1,1,2,0),(1,-1,0,2),(2,1,0,1),(2,-1,1,0)):
            first=len(positions)
            subdivisions=16 if part<6 else 1
            for row in range(subdivisions+1):
                for column in range(subdivisions+1):
                    a=column/subdivisions*2-1;b=row/subdivisions*2-1;p=list(center);p[axis]+=sign*half[axis];p[u]+=a*half[u];p[v]+=b*half[v];n=[0,0,0];n[axis]=sign
                    if part==1:
                        offset=[(p[k]-center[k])/half[k]for k in range(3)];magnitude=math.sqrt(sum(v*v for v in offset));p=[center[k]+offset[k]*half[k]/magnitude for k in range(3)];n=[offset[k]/half[k]for k in range(3)];norm=math.sqrt(sum(v*v for v in n));n=[v/norm for v in n]
                    positions.append(p);normals.append(n);uvs.append((column/subdivisions,row/subdivisions))
            for row in range(subdivisions):
                for column in range(subdivisions):
                    a=first+row*(subdivisions+1)+column;b=a+1;c=a+subdivisions+1;d=c+1;indices.extend((a,b,d,a,d,c))
        n=len(positions);attributes=dict(POSITION=accessor(positions,'3f','VEC3',5126,[min(p[i]for p in positions)for i in range(3)],[max(p[i]for p in positions)for i in range(3)]),NORMAL=accessor(normals,'3f','VEC3',5126),TEXCOORD_0=accessor(uvs,'2f','VEC2',5126),WEIGHTS_0=accessor([(1,0,0,0)]*n,'4f','VEC4',5126),JOINTS_0=accessor([(joint,0,0,0)]*n,'4H','VEC4',5123))
        index=accessor([(i,)for i in indices],'H','SCALAR',5123)
        primitives.append(dict(attributes=attributes,indices=index,material=len(materials),mode=4));materials.append(dict(name='Face' if part==1 else 'Robot part '+str(part),pbrMetallicRoughness=dict(baseColorFactor=color,metallicFactor=0,roughnessFactor=.8)))
    nodes=[dict(name='Robot mesh',mesh=0,skin=0),dict(name='Hip',translation=joints[0],children=[2,3,4,5])]
    for i,p in enumerate(joints[1:]):nodes.append(dict(name=('Left leg','Right leg','Left arm','Right arm')[i],translation=[p[k]-joints[0][k]for k in range(3)]))
    inverse=[]
    for x,y,z in joints:inverse.append((1,0,0,0,0,1,0,0,0,0,1,0,-x,-y,-z,1))
    inv=accessor(inverse,'16f','MAT4',5126)
    animations=[]
    for clip,duration in (('Idle',1.5),('Walk',1.0),('Run',.6)):
        times=[duration*k/4 for k in range(5)];time=accessor([(t,)for t in times],'f','SCALAR',5126,[0],[duration]);samplers=[];channels=[]
        if clip=='Idle':
            poses=[(0,1.1+math.sin(k*math.pi/2)*.01,0)for k in range(5)];a=accessor(poses,'3f','VEC3',5126);samplers.append(dict(input=time,output=a,interpolation='LINEAR'));channels.append(dict(sampler=0,target=dict(node=1,path='translation')))
        else:
            for joint in range(1,5):
                amplitude=(.65 if joint<3 else .45)*(1.6 if clip=='Run'else 1);phase=-1 if joint in (2,3)else 1
                rotations=[]
                for k in range(5):angle=math.sin(k*math.pi/2)*amplitude*phase;rotations.append((math.sin(angle/2),0,0,math.cos(angle/2)))
                a=accessor(rotations,'4f','VEC4',5126);channels.append(dict(sampler=len(samplers),target=dict(node=joint+1,path='rotation')));samplers.append(dict(input=time,output=a,interpolation='LINEAR'))
        animations.append(dict(name=clip,samplers=samplers,channels=channels))
    data=dict(asset=dict(version='2.0',generator='RollingMesh procedural sample'),scene=0,scenes=[dict(nodes=[0,1])],nodes=nodes,meshes=[dict(primitives=primitives)],materials=materials,skins=[dict(joints=[1,2,3,4,5],inverseBindMatrices=inv,skeleton=1)],animations=animations,buffers=[dict(byteLength=len(binary))],bufferViews=views,accessors=accessors)
    encoded=json.dumps(data,separators=(',',':')).encode();encoded+=b' '*(-len(encoded)%4);binary.extend(b'\0'*(-len(binary)%4));payload=struct.pack('<II',len(encoded),0x4e4f534a)+encoded+struct.pack('<II',len(binary),0x004e4942)+binary
    output=Path(output);output.parent.mkdir(parents=True,exist_ok=True);output.write_bytes(struct.pack('<III',0x46546c67,2,12+len(payload))+payload)
    print('Generated',output)
if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--output',type=Path,required=True);build(parser.parse_args().output)
