pub struct SystemTime {
    nanos: u64,
}

pub struct Duration {
    nanos: u64,
}

pub struct SystemTimeError {
    code: i32,
}

pub const UNIX_EPOCH: SystemTime = SystemTime { nanos: 0 };

extern "C" {
    pub fn __nbrust_now_nanos() -> u64;
}

impl SystemTime {
    pub fn now() -> SystemTime {
        let n = unsafe { __nbrust_now_nanos() };
        return SystemTime { nanos: n };
    }

    pub fn duration_since(&self, earlier: SystemTime) -> Result<Duration, SystemTimeError> {
        if self.nanos >= earlier.nanos {
            return Result::Ok(Duration { nanos: self.nanos - earlier.nanos });
        }
        return Result::Err(SystemTimeError { code: 1 });
    }
}

impl Duration {
    pub fn as_nanos(&self) -> u64 {
        return self.nanos;
    }
}
