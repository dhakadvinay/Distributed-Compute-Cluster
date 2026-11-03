CC      = gcc
CFLAGS  = -Wall -Wextra -Werror -O2 -pthread -D_DEFAULT_SOURCE -Icommon
LDFLAGS = -pthread

COMMON_OBJS = common/logger.o common/discovery.o
SCHED_OBJS  = scheduler/main.o scheduler/cli.o $(COMMON_OBJS)

.PHONY: all clean

all: scheduler

scheduler: $(SCHED_OBJS)
	$(CC) $(CFLAGS) -o $@ $(SCHED_OBJS) $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f scheduler worker client common/*.o scheduler/*.o worker/*.o client/*.o