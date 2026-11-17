// TM-AMTS geometry: swept BVH broad phase, Gram barycentrics and finite-radius closest features.
struct MotionTriangle {float4 previous[3];float4 current[3];float4 restGram;float4 currentGram;};
struct MeshNode {float4 minimum,maximum;uint4 meta;};
StructuredBuffer<MotionTriangle> meshTriangles:register(t5);
StructuredBuffer<MeshNode> meshNodes:register(t6);
struct SurfaceHit {bool hit,limited;float time;uint faceId;float3 normal,endNormal,hitPoint,endPoint,displacement;};
float3 meshUnit(float3 v){float d=dot(v,v);return d>1e-24?v*rsqrt(d):float3(0,1,0);}
void triangleAt(MotionTriangle t,float alpha,out float3 a,out float3 b,out float3 c){a=lerp(t.previous[0].xyz,t.current[0].xyz,alpha);b=lerp(t.previous[1].xyz,t.current[1].xyz,alpha);c=lerp(t.previous[2].xyz,t.current[2].xyz,alpha);}
float3 triangleClosest(float3 p,float3 a,float3 b,float3 c,out float3 bary){float3 e=b-a,f=c-a,v=p-a;float g00=dot(e,e),g01=dot(e,f),g11=dot(f,f);precise float det=g00*g11-g01*g01;
 if(det>1e-8*g00*g11&&g00>0&&g11>0){float u=(dot(v,e)*g11-dot(v,f)*g01)/det,w=(dot(v,f)*g00-dot(v,e)*g01)/det;if(u>=0&&w>=0&&u+w<=1){bary=float3(1-u-w,u,w);return a+e*u+f*w;}}
 float3 vertices[3]={a,b,c},best=a;bary=float3(1,0,0);float distance=dot(p-a,p-a);
 for(uint i=0;i<3;++i){uint j=(i+1)%3;float3 edge=vertices[j]-vertices[i];float den=dot(edge,edge),u=den>1e-24?saturate(dot(p-vertices[i],edge)/den):0;float3 q=vertices[i]+edge*u;float d=dot(p-q,p-q);if(d<distance){distance=d;best=q;bary=0;bary[i]=1-u;bary[j]=u;}}
 return best;
}
bool meshBounds(float3 start,float3 end,MeshNode node,float radius,float upper){float entry=0,exit=upper;for(uint axis=0;axis<3;++axis){float mn=node.minimum[axis]-radius,mx=node.maximum[axis]+radius,d=end[axis]-start[axis];if(abs(d)<1e-20){if(start[axis]<mn||start[axis]>mx)return false;}else{float t0=(mn-start[axis])/d,t1=(mx-start[axis])/d;if(t0>t1){float temp=t0;t0=t1;t1=temp;}entry=max(entry,t0);exit=min(exit,t1);if(entry>exit)return false;}}return true;}
float3 transportMeshNormal(float3 n,float3 a,float3 b,float3 c,float3 a1,float3 b1,float3 c1){float3 u=b-a,w=cross(u,c-a),u1=b1-a1,w1=cross(u1,c1-a1);if(dot(u,u)<1e-20||dot(w,w)<1e-20||dot(u1,u1)<1e-20||dot(w1,w1)<1e-20)return n;u=normalize(u);w=normalize(w);u1=normalize(u1);w1=normalize(w1);return meshUnit(u1*dot(n,u)+cross(w1,u1)*dot(n,cross(w,u))+w1*dot(n,w));}
float staticMeshTime(float3 start,float3 end,float3 a,float3 b,float3 c,float radius,float upper){
 float best=upper+1,tolerance=max(2e-6,radius*.001);float3 bary;if(length(start-triangleClosest(start,a,b,c,bary))<=radius+tolerance)return 0;float3 velocity=end-start,face=cross(b-a,c-a);
 if(dot(face,face)>1e-24){face=normalize(face);float d=dot(start-a,face),v=dot(velocity,face);if(abs(v)>1e-20){for(uint side=0;side<2;++side){float t=((side==0?radius:-radius)-d)/v;if(t>=0&&t<=upper&&t<best){float3 p=start+velocity*t;if(length(p-triangleClosest(p,a,b,c,bary))<=radius+tolerance)best=t;}}}}
 float3 points[3]={a,b,c};for(uint i=0;i<3;++i){float3 p=points[i],edge=points[(i+1)%3]-p,w=start-p;float ee=dot(edge,edge);
  if(ee>1e-24){float3 m=w-edge*(dot(w,edge)/ee),n=velocity-edge*(dot(velocity,edge)/ee);float nn=dot(n,n);if(nn>1e-24){float center=-dot(m,n)/nn;float3 nearest=m+n*center;float gap=radius*radius-dot(nearest,nearest);if(gap>=0){float t=center-sqrt(gap/nn),u=dot(start+velocity*t-p,edge)/ee;if(t>=0&&t<=upper&&t<best&&u>=0&&u<=1)best=t;}}}
  float vv=dot(velocity,velocity);if(vv>1e-24){float center=-dot(w,velocity)/vv;float3 nearest=w+velocity*center;float gap=radius*radius-dot(nearest,nearest);if(gap>=0){float t=center-sqrt(gap/vv);if(t>=0&&t<=upper&&t<best)best=t;}}
 }return best;
}
SurfaceHit sweepMeshTriangle(float3 start,float3 end,float radius,MotionTriangle tri,float alpha0,float alpha1,float upper){
 SurfaceHit result=(SurfaceHit)0;float3 a,b,c,a1,b1,c1;triangleAt(tri,alpha0,a,b,c);triangleAt(tri,alpha1,a1,b1,c1);
 float bound=length(end-start)+max(length(a1-a),max(length(b1-b),length(c1-c))),time=0,tolerance=max(2e-6,radius*.001);float3 bary=0,q=0,p=start,at=a,bt=b,ct=c;
 float3 translation=a1-a;bool translating=length((b1-b)-translation)<=1e-8&&length((c1-c)-translation)<=1e-8;
 if(translating){time=staticMeshTime(start,end-translation,a,b,c,radius,upper);if(time>upper)return result;at=lerp(a,a1,time);bt=lerp(b,b1,time);ct=lerp(c,c1,time);p=lerp(start,end,time);q=triangleClosest(p,at,bt,ct,bary);}
 if(!translating)
 [loop]for(uint iteration=0;;++iteration){at=lerp(a,a1,time);bt=lerp(b,b1,time);ct=lerp(c,c1,time);p=lerp(start,end,time);q=triangleClosest(p,at,bt,ct,bary);float distance=length(p-q);
  if(distance<=radius+tolerance)break;if(time>=upper||bound<1e-20)return result;
  if(iteration>=95){result.limited=true;break;}
  float next=time+(distance-radius)*.9/bound;if(next>upper)return result;if(next<=time){result.limited=true;break;}time=next;
 }
 float3 motion=a1*bary.x+b1*bary.y+c1*bary.z-(a*bary.x+b*bary.y+c*bary.z),normal=p-q;
 if(min(bary.x,min(bary.y,bary.z))>1e-5){float3 face=cross(bt-at,ct-at);if(dot(face,face)>1e-24){float side=dot(normal,face);if(abs(side)<1e-20)side=-dot(end-start-motion,face);normal=face*(side<0?-1:1);}}
 if(dot(normal,normal)<1e-20){normal=cross(bt-at,ct-at);if(dot(normal,normal)<1e-24)normal=-(end-start-motion);if(dot(normal,end-start-motion)>0)normal=-normal;}
 normal=meshUnit(normal);result.hit=true;result.time=time;result.faceId=(uint)tri.previous[0].w;result.normal=normal;result.endNormal=transportMeshNormal(normal,at,bt,ct,a1,b1,c1);result.hitPoint=q;result.endPoint=a1*bary.x+b1*bary.y+c1*bary.z;result.displacement=motion;return result;
}
SurfaceHit sweepMesh(float3 start,float3 end,float radius,float alpha0,float alpha1,float upper){SurfaceHit best=(SurfaceHit)0;best.time=upper;uint node=0;
 [loop]while(node<pc.meshCounts.x){MeshNode b=meshNodes[node];if(!meshBounds(start,end,b,radius+max(2e-6,radius*.001),best.time)){node=b.meta.z;continue;}
  if(b.meta.y!=0){for(uint k=b.meta.x;k<b.meta.x+b.meta.y;++k){SurfaceHit hit=sweepMeshTriangle(start,end,radius,meshTriangles[k],alpha0,alpha1,best.time);if(hit.hit&&(!best.hit||hit.time<best.time))best=hit;}}
  ++node;
 }return best;
}
