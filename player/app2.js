var fs = require('fs');

var Sid = {
    fd : null,
    openSid: () => {
        return new Promise((resolve,reject) => {
            fs.open('/dev/sid','r+', (err, fd) => {
                if(err) {
                    reject(err);
                } else {
                    Sid.fd = fd;
                    resolve(fd);
                }
            });
        });
    },
    // hardsid protocol: value, register, then a 16-bit delay in SID cycles, low byte first
    writeSid: (reg,value,cycles = 0) => {
        return new Promise((resolve,reject) => {
            var buf = Buffer.from([value & 0xff, reg & 0x1f, cycles & 0xff, (cycles >> 8) & 0xff]);
            fs.write(Sid.fd,buf,0,4,(err,written) => {
                if(err) {
                    reject(err);
                } else {
                    resolve(written);
                }
            });
        });
    },
    closeSid: () => {
        console.log('Closing Sid device.');
        fs.closeSync(Sid.fd);
    }
}


Sid.openSid().then((fd) => {
    console.log('Opened Sid device. ' + fd);
    return Sid.writeSid(0,255).then((bytes) => {
        console.log('Written ' + bytes + ' bytes.');
    }).finally(Sid.closeSid);
}).catch((error) => {
    console.log(error);
});
