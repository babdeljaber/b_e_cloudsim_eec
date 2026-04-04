//
//  Scheduler.hpp
//  CloudSim
//

#ifndef Scheduler_hpp
#define Scheduler_hpp

#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Interfaces.h"

class Scheduler {
public:
    Scheduler() {}

    void Init();
    void MigrationComplete(Time_t time, VMId_t vm_id);
    void NewTask(Time_t now, TaskId_t task_id);
    void PeriodicCheck(Time_t now);
    void Shutdown(Time_t now);
    void TaskComplete(Time_t now, TaskId_t task_id);
    void OnMachineReady(Time_t time, MachineId_t machine_id);
    void RelieveMemPressure(Time_t time, MachineId_t machine_id);
    bool vm_ready_for_task(VMId_t vm_id);
    MachineId_t findMachine(VMId_t vm_id, VMInfo_t vm_info, MachineId_t source, Time_t now);

private:
    void updateUtil(double update, MachineId_t id);

    std::vector<VMId_t> vms;
    std::vector<MachineId_t> machines;

    std::unordered_set<MachineId_t> sleeping;

};

#endif /* Scheduler_hpp */