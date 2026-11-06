CC      = gcc
CFLAGS  = -Wall -Wextra -Werror -O2 -pthread -D_DEFAULT_SOURCE -Icommon
LDFLAGS = -pthread

COMMON_OBJS = common/logger.o common/discovery.o common/net.o
SCHED_OBJS  = scheduler/main.o scheduler/cli.o scheduler/state.o \
              scheduler/log_buffer.o scheduler/cron.o scheduler/handlers.o $(COMMON_OBJS)
CLIENT_OBJS = client/main.o client/cli.o client/commands.o \
              client/repl.o $(COMMON_OBJS)
WORKER_OBJS = worker/main.o worker/cli.o worker/output_capture.o \
              worker/runner.o $(COMMON_OBJS)

.PHONY: all clean

all: scheduler client worker

scheduler: $(SCHED_OBJS)
	$(CC) $(CFLAGS) -o $@ $(SCHED_OBJS) $(LDFLAGS)



client: $(CLIENT_OBJS)
	$(CC) $(CFLAGS) -o $@ $(CLIENT_OBJS) $(LDFLAGS)

worker: $(WORKER_OBJS)
	$(CC) $(CFLAGS) -o $@ $(WORKER_OBJS) $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f scheduler worker client common/*.o scheduler/*.o worker/*.o client/*.o