package music.gibgob.link;
public class WireTest {
    public static void main(String[] args) {
        int[] seen={0};
        Wire w=new Wire(d->{assert Wire.number(d,6)==129; seen[0]++;});
        byte[] frame=new byte[36];
        System.arraycopy(Wire.request(0,1,1,0),0,frame,0,9);
        frame[35]=(byte)247;
        for(int i=0;i<=36;i++){
            w.receive(frame,0,i);
            w.receive(new byte[]{(byte)248},0,1);
            w.receive(frame,i,36-i);
        }
        w.receive(frame,0,30);
        w.receive(frame,35,1);
        frame[1]=0;
        w.receive(frame,0,36);
        assert seen[0]==37;
        assert Wire.number(Wire.request(6,127,100,16383),9)==16383;
    }
}
