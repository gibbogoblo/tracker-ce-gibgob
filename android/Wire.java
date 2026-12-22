package music.gibgob.link;
import java.util.Arrays;

final class Wire {
    interface Handler { void frame(byte[] data); }
    private final Handler target;
    private final byte[] frame = new byte[36];
    private int used;
    Wire(Handler target) { this.target = target; }

    static byte[] request(int op, int index, int value, int key) {
        return new byte[]{(byte)240,125,'G','G',1,(byte)op,(byte)index,(byte)value,0,
                          (byte)(key&127),(byte)(key>>7),(byte)247};
    }
    static int number(byte[] data,int pos) { return data[pos] | (data[pos+1]<<7); }

    synchronized void receive(byte[] msg,int offset,int count) {
        for(int i=offset;i<offset+count;i++) {
            int b=msg[i]&255;
            if(b>=248) continue;
            if(b==240) { used=1; frame[0]=msg[i]; continue; }
            if(used==0) continue;
            if(b==247 && used==35 && frame[1]==125 && frame[2]=='G' &&
               frame[3]=='G' && frame[4]==1 && frame[5]<=8) {
                frame[35]=msg[i];
                target.frame(frame.clone());
            }
            if(b>=128 || used>=35) used=0;
            else frame[used++]=msg[i];
        }
    }
}
