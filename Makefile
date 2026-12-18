CC      = gcc
CFLAGS  = -Wall -Wextra -Werror -O2 -pthread -D_DEFAULT_SOURCE -Icommon
LDFLAGS = -pthread

COMMON_OBJS = common/logger.o common/discovery.o common/net.o common/hash.o
SCHED_OBJS  = scheduler/main.o scheduler/cli.o scheduler/state.o \
              scheduler/log_buffer.o scheduler/cron.o scheduler/handlers.o $(COMMON_OBJS)
CLIENT_OBJS = client/main.o client/cli.o client/commands.o \
              client/repl.o $(COMMON_OBJS)
WORKER_OBJS = worker/main.o worker/cli.o worker/output_capture.o \
              worker/runner.o worker/drain.o worker/cache.o $(COMMON_OBJS)

.PHONY: all clean

all: bin/scheduler bin/worker bin/client

bin/scheduler: $(SCHED_OBJS)
	mkdir -p bin
	$(CC) $(CFLAGS) -o $@ $(SCHED_OBJS) $(LDFLAGS)

bin/client: $(CLIENT_OBJS)
	mkdir -p bin
	$(CC) $(CFLAGS) -o $@ $(CLIENT_OBJS) $(LDFLAGS)

bin/worker: $(WORKER_OBJS)
	mkdir -p bin
	$(CC) $(CFLAGS) -o $@ $(WORKER_OBJS) $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf bin
	rm -f common/*.o scheduler/*.o worker/*.o client/*.o