F = ../../firmware
Q = $(F)/Middlewares/qpc
CPPFLAGS = -I. -I$(F)/QP -I$(F)/Devices -I$(F)/App -I$(Q)/include -I$(Q)/ports/posix-qv -DDRAWERLOG_TICK_HZ=1000 -DBUILD_ID='"host-functional"'
SRC = host.c card.c $(addprefix $(F)/QP/,contact.c console.c storage.c sensor.c sd_stream.c) $(F)/App/drawer.c $(F)/App/archive.c $(F)/Devices/mpu6050.c
SRC += $(Q)/ports/posix-qv/qf_port.c $(addprefix $(Q)/src/qf/,qep_hsm.c qf_act.c qf_actq.c qf_qact.c qf_time.c qf_dyn.c qf_mem.c qf_ps.c qf_qeq.c)
all:
	$(CC) -std=gnu11 -g -O1 -Wall -Wextra -Werror $(CPPFLAGS) $(SRC) -pthread -o ../build/test_qp_product
