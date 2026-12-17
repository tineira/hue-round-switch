// Hue Round | T3 tabletop switch | white PLA and black ASA | build 1, mm. Z=0 on table, X+ toward USB.
// Seeed v1.1 board EAGLE J6/J7/J8; XIAO ESP32-S3 series datasheet table 7-5.
// Measure the standoffs before printing the full carrier. Test with an inert battery dummy.
part = "exploded"; // [exploded,closed,section,body,base,carrier,bezel,dummy,glass,antenna,plug,posts]
diameter=50.4;
wall=1.2;
ivory_rim=2.0;
fit=.25; // radial gap at black face
flange=.8;
cap=1.0;
pack_diag=47.14; // measured across the actual pouch, not an ideal rectangle
glass_d=42.97;
glass_to_usb_bottom=17.9;
pack=[24.86,42.74,7.53];
antenna=[37.7,18];
plug_size=[8.94,4.46];
opening=[11,8];
port_drop=16.3; // estimated center measured down from glass
switch_drop=5.55; // estimated center measured down from glass
post_drop=7.6; // glass to exposed end of brass post, provisional
post_d=3.6; // provisional outer diameter, not thread size
post_play=0.35;
port_angle=0; // whole electronic assembly, leave at 0 for T3
spread=14;
$fn=96;
/* [Hidden] */
R=diameter/2; I=R-wall; eps=.02;
floor_t=1.6; pocket=9.0; zDeck=floor_t+pocket; deck_t=1.0;
zElect=zDeck+deck_t+.55; face=zElect+glass_to_usb_bottom; H=face+flange+cap;
front_r=R-ivory_rim;
guide_r=22.10;
zUSB=face-port_drop; zSW=face-switch_drop;
bolt=[for(a=[180,33,-33]) [23.25*cos(a),23.25*sin(a)]];
pads=[[11.811,-15.621],[-11.811,-15.621],[0,19.431]];
ar=I-.18; arc=antenna[0]*180/(PI*ar); arBase=face-antenna[1]-.25;
colorA="#f2f1eb"; colorB="#dad9d4";
echo(OD=diameter,ID=2*I,H=H,glass=face,delta=I-pack_diag/2,usb=zUSB,antenna_sweep=arc);
assert(pack_diag>=max(pack[0],pack[1]) && pack_diag<=norm([pack[0],pack[1]]));
assert(I>pack_diag/2+.35 && pocket>pack[2]+1);
assert(ar-1.8>glass_d/2+.4 && arc<98 && arBase>=zDeck);
assert(abs(port_angle)<.001,"T3 fasteners follow the fixed USB orientation.");
module disc(r,z,h) {translate([0,0,z])cylinder(r=r,h=h);}
module ring(ro,ri,z,h){difference(){disc(ro,z,h);disc(ri,z-eps,h+2*eps);}}
module box(x,y,z,w,l,h){translate([x-w/2,y-l/2,z])cube([w,l,h]);}
module at(P){for(p=P)translate([p[0],p[1],0])children();}
module cut(w,h,z,rad=1.2){
 hull()for(i=[-1,1],j=[-1,1])
 translate([17,i*(w/2-rad),z+j*(h/2-rad)])rotate([0,90,0])cylinder(r=rad,h=15,$fn=20);
}
module edge_sector(radius1,radius2,z,h,a,da){
 rotate([0,0,a])rotate_extrude(angle=da) translate([radius1,z])square([radius2-radius1,h]);
}
// Three scallops on the bezel pass the screw bosses. The collar follows their outline.
module scallops(clearance,z,h){
 intersection(){
  at(bolt)disc(2.85+clearance,z,h);
  ring(28,guide_r-clearance,z-eps,h+2*eps);
 }
}
module bezel(){
 difference(){
  union(){
   disc(I-.30,face,flange);
   disc(front_r-fit,face,flange+cap);
  }
  disc(20.95,face-eps,flange+cap+2*eps);
  scallops(fit,face-.1,flange+cap+.2);
 }
}
module shell(){
 difference(){
  union(){
   ring(R,I,floor_t,H-floor_t);
   // Face-down print. Stop the wider black flange behind the white collar.
   ring(R,front_r,face+flange,cap);
   intersection(){
    scallops(0,face+flange,cap);
    disc(R-.1,face+flange-eps,cap+2*eps);
   }
   at(bolt){
    disc(2.15,floor_t,20);
    disc(2.85,zDeck+deck_t,2.2); // stop shoulders
   }
  }
  // Clear a straight rear insertion path through all three shoulders.
  disc(guide_r,floor_t-eps,20.1);
  at(bolt)disc(.65,floor_t-eps,7.6);
  cut(opening[0],opening[1],zUSB);
  rotate([0,0,206.23])cut(9.4,4.3,zSW,.8);
  // Trim shoulders to the continuous skin.
  ring(R+4,R,0,H+1);
 }
}
module feet(){for(i=[-1,1],j=[-1,1])translate([i*16.5,j*8.0,0])children();}
module packStops(h){
 for(i=[-1,1]){
  if(i<0)box(0,i*22.47,floor_t-eps,8,1,h+eps);
  else for(k=[-1,1])box(k*5.4,i*22.34,floor_t-eps,2.4,.88,h+eps);
  for(j=[-1,1])box(i*13.55,j*10,floor_t-eps,1,9,h+eps);
 }
}
module bottom(){
 difference(){
  union(){
   disc(R,0,floor_t);
   feet()disc(1.9,floor_t-eps,pocket+eps);
   packStops(pocket-.35);
  }
  at(bolt){disc(.92,-eps,3);disc(1.62,-eps,.82);}
 }
}
// Three shallow cups locate the ends. No fastener runs through the battery bay.
module deck(){
 difference(){
  union(){
   disc(I-.35,zDeck,deck_t);
   at(pads)disc(post_d/2+post_play+1,zDeck+deck_t-eps,face-post_drop+.7-zDeck-deck_t+eps);
  }
  at(pads)disc(post_d/2+post_play,face-post_drop,2);
  at(bolt)disc(2.47,zDeck-eps,deck_t+2*eps);
  box(22,0,zDeck-eps,13,11.7,deck_t+2*eps);
  edge_sector(21.68,I+1,zDeck-eps,face-zDeck,41,98);
 }
}
module brass(){
 color("#BD8847")at(pads)disc(post_d/2,face-post_drop,post_drop-4.25);
}
module electronics(){
 color("#171D21")disc(glass_d/2,face-3.05,3.05);
 color("#223131")disc(21.5,face-4.25,1.2);
 brass();
 color("#44474a")for(j=[-1,1])box(9.652,7.62*j,zUSB+2.8,18.28,2.5,face-4.25-zUSB-2.8);
 color("#2a514e")box(9.652,0,zUSB+1.6,21,17.8,1.2);
 color("#adb0b3")box(18.302,0,zUSB-1.6,7.3,8.98,3.2);
 color("#929b99")box(6,0,zElect+.45,11.5,12,2.75);
 color("#ede7da")box(17.4,0,face-7.55,4.8,7.5,3.3);
 color("#545956")rotate([0,0,206.23])box(20.6,0,zSW-.8,3.6,5,1.6);
}
module aerial(){
 // Conservative 1.8 thick envelope including solder joint. Cable routing is not modelled.
 color("#db9e42")edge_sector(ar-1.8,ar,arBase,antenna[1],90-arc/2,arc);
}
module USBplug(){box(32,0,zUSB-plug_size[1]/2,20,plug_size[0],plug_size[1]);}
// Clip only the corners outside the measured diagonal. This is a centered envelope, not a scan.
module battery(){
 color("#a6b2b5") intersection(){
  box(0,0,floor_t,pack[0],pack[1],pack[2]);
  disc(pack_diag/2,floor_t-.1,pack[2]+.2);
 }
}
module study(g){
 color(colorB)bottom();
 translate([0,0,g])battery();
 translate([0,0,2*g])color("#71a499")deck();
 translate([0,0,3*g]){electronics();aerial();}
 translate([0,0,4*g])color("#202329")bezel();
 translate([0,0,6*g])color(colorA)shell();
}
if(part=="bezel")translate([0,0,-face])bezel();
if(part=="test-bezel")bezel();
if(part=="closed")study(0);
if(part=="exploded")study(spread);
if(part=="section")difference(){study(0);box(0,-30,-1,70,60,45);}
if(part=="body")translate([0,0,H])rotate([180,0,0])shell();
if(part=="base")bottom();
if(part=="carrier")translate([0,0,-zDeck])deck();

if(part=="dummy")translate([0,0,-floor_t])battery();
if(part=="glass")electronics();
if(part=="antenna")aerial();
if(part=="plug")USBplug();
if(part=="posts")brass();
if(part=="test-shell")shell();
if(part=="test-deck")deck();
if(part=="test-battery")battery();
